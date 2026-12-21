#!/usr/bin/env python3
"""最小OSLab agent循环：单模型、命令与验收、完整课程任务。"""
from __future__ import annotations

import argparse
import hashlib
import json
import os
from pathlib import Path
import shutil
import signal
import subprocess
import sys
import time
import tomllib
import urllib.error
import urllib.request


API = 'https://api.deepseek.com/chat/completions'
MODEL = 'deepseek-flash'
# 版本由开跑前对照官方模型表确认。API 可能只返回滚动别名，另存服务端原值。
REVISION = 'DeepSeek-V4.1-Flash-1214'
# 课程统一按 2026-12-18 公布的人民币高峰价折算预算，用量排名不打缓存折扣。
INPUT_PER_MILLION, CACHED_PER_MILLION, OUTPUT_PER_MILLION = 2.0, 0.04, 8.0
SKIP = shutil.ignore_patterns('.git', '.planning', 'build', 'target', '__pycache__',
                              'maintainer', 'controls', 'tests', 'testing')
TOOL = {'type': 'function', 'function': {
    'name': 'shell', 'description': '在隔离目录读写源码、构建和定点诊断。没有交互stdin，运行测试使用verify。',
    'parameters': {'type': 'object', 'properties': {
        'command': {'type': 'string'},
        'timeout': {'type': 'integer', 'description': '期限秒，1至300；默认60。'}},
        'required': ['command']}}}
VERIFY_TOOL = {'type': 'function', 'function': {
    'name': 'verify', 'description': '重建完整内核，检查全部公开用例及正常shell文件操作、mGBA运行。',
    'parameters': {'type': 'object', 'properties': {}}}}


def write_json(path, value):
    temporary = path.with_suffix(path.suffix + '.tmp')
    temporary.write_text(json.dumps(value, ensure_ascii=False, indent=2) + '\n')
    temporary.replace(path)


def append(path, value):
    with path.open('a') as stream:
        stream.write(json.dumps({'timestamp': time.time(), **value}, ensure_ascii=False) + '\n')


def prepare(source, work, language):
    """只复制允许输入；reference、教师文件、宿主Home与凭据均不挂给工具。"""
    work.mkdir(parents=True, exist_ok=False)
    course = work / 'course'
    course.mkdir()
    for relative in ('labs', 'firmware', 'user', 'tools/minifs', 'kernel/' + language + '-kernel'):
        shutil.copytree(source / relative, course / relative, ignore=SKIP, symlinks=False)
    shutil.copy2(source / 'tools/course_paths.py', course / 'tools/course_paths.py')
    (course / 'docs').mkdir()
    for name in ('spec', 'lab-requirements', 'lab-manual'):
        pdf = source / 'docs' / (name + '.pdf')
        shutil.copy2(pdf, course / 'docs' / pdf.name)
        subprocess.run(['pdftotext', '-layout', str(pdf),
                        str(course / 'docs' / (name + '.txt'))], check=True)
    project = course / 'kernel' / (language + '-kernel')
    shutil.copytree(project / 'src', work / 'initial-src')
    (project / 'build').mkdir(exist_ok=True)
    for name in ('tmp', 'logs', 'notes', 'model-build', 'verify-build'):
        (work / name).mkdir()
    return project


def sandbox(work, language, *, verify=False):
    """父进程持API凭据；命令只见白名单课程输入和离线编译工具。"""
    project = '/course/kernel/' + language + '-kernel'
    args = ['bwrap', '--unshare-all', '--die-with-parent', '--new-session',
            '--ro-bind', '/usr', '/usr', '--symlink', 'usr/bin', '/bin',
            '--symlink', 'usr/lib', '/lib', '--symlink', 'usr/lib64', '/lib64',
            '--proc', '/proc', '--dev', '/dev', '--dir', '/etc',
            '--ro-bind', '/etc/ld.so.cache', '/etc/ld.so.cache',
            '--dir', '/home/agent', '--bind', str(work / 'tmp'), '/tmp',
            '--ro-bind', str(work / 'course'), '/course',
            '--ro-bind', str(work / 'logs'), '/logs',
            '--ro-bind', str(work / 'verify-build'), '/evidence',
            '--bind', str(work / 'notes'), '/notes',
            '--bind', str(work / ('verify-build' if verify else 'model-build')), project + '/build']
    if not verify:
        args += ['--bind', str(work / 'course' / 'kernel' / (language + '-kernel') / 'src'), project + '/src']
    # rustup的离线工具链/缓存作为只读输入；不暴露整个Home或shell配置。
    for variable, fallback, destination in (
        ('RUSTUP_HOME', '.rustup', '/opt/rustup'),
        ('CARGO_HOME', '.cargo', '/opt/cargo')):
        home = Path(os.environ.get(variable, str(Path.home() / fallback)))
        if home.is_dir():
            # cargo只需要bin与registry；避免把凭据文件一起挂入。
            children = ('bin', 'registry') if variable == 'CARGO_HOME' else ('toolchains', 'update-hashes', 'settings.toml')
            for child in children:
                if (home / child).exists():
                    args += ['--ro-bind', str(home / child), destination + '/' + child]
    args += ['--clearenv', '--setenv', 'HOME', '/home/agent',
             '--setenv', 'PATH', '/opt/cargo/bin:/usr/bin:/bin',
             '--setenv', 'RUSTUP_HOME', '/opt/rustup', '--setenv', 'CARGO_HOME', '/opt/cargo',
             '--setenv', 'LANG', 'C.UTF-8', '--setenv', 'OSLAB_ROOT', '/course',
             '--chdir', project]
    return args


# 每一行都先等到前一个程序真正交回终端。编辑器接收第二行时仍在普通模式。
SMOKE_ACTIONS = (
    (b'oslab> ', b'editor agent-notes\n'),
    (b'NORMAL ', b'iOSLab harness file check\n\x1b:wq\n'),
    (b'oslab> ', b'cat agent-notes\n'),
    (b'oslab> ', b'rm agent-notes\n'),
    (b'oslab> ', b'cat agent-notes\n'),
    (b'oslab> ', b'mgba pokemon.gba --frames 8\n'),
    (b'oslab> ', b'exit\n'),
)


def shell_error(output: bytes, sent: list[dict]) -> str | None:
    """每条命令只看本次输入到下一个提示符之间的输出。"""
    if len(sent) < len(SMOKE_ACTIONS):
        command = SMOKE_ACTIONS[len(sent)][1].split()[0].decode()
        return f'交互中断，未能输入 {command}'

    def response(i):
        return output[sent[i]['after_offset']:sent[i + 1]['guest_offset']]

    if b'editor: saved' not in response(1):
        return 'editor 没有报告保存成功'
    if b'OSLab harness file check' not in response(2):
        return 'cat 没读回刚保存的文字'
    if b'cat: file not found' not in response(4):
        return 'rm 后再读同名文件，cat 没有报告文件不存在'
    game = response(5)
    for message in ('mGBA 已从 MiniFS 把 ROM 读入用户堆', '卡带使用 128 KiB Flash',
                    '已启用卡带时钟', '已把 Flash 写回 MiniFS'):
        if message.encode() not in game:
            return f'mGBA 没有输出“{message}”'
    return None


def command(work, language, text, timeout=60, *, verify=False, shell_exit=False, smoke=False):
    """完整输出写在模型不可改的日志目录，只将有限长度反馈放入下一轮。"""
    target = work / 'logs' / ('command-' + str(time.time_ns()) + '.log')
    start = time.monotonic()
    timed_out = False
    before_scopes = set((work / 'verify-build').glob('launch-*/scope-summary.json'))
    with target.open('wb') as output:
        child = subprocess.Popen([*sandbox(work, language, verify=verify), '/bin/sh', '-c', text],
                                 stdin=subprocess.PIPE if shell_exit else subprocess.DEVNULL,
                                 stdout=output, stderr=subprocess.STDOUT,
                                 env={'PATH': '/usr/bin:/bin', 'LANG': 'C.UTF-8'},
                                 start_new_session=True)
        try:
            input_rows, cursor = [], None
            actions = SMOKE_ACTIONS if smoke else ((b'oslab> ', b'exit\n'),)
            action_index = 0
            deadline = start + max(1, int(timeout))
            while child.poll() is None:
                if time.monotonic() >= deadline:
                    raise subprocess.TimeoutExpired(text, timeout)
                # 原judge确认本轮所选记录已齐后，才向正常shell发送普通输入。
                # 不要求内核额外打印评分hook，也不让UART测试提前收到这些字节。
                if shell_exit and action_index < len(actions):
                    data = target.read_bytes()
                    if cursor is None:
                        for scope in set((work / 'verify-build').glob('launch-*/scope-summary.json')) - before_scopes:
                            if json.loads(scope.read_text()).get('scope_complete'):
                                end = data.rfind(b'@@OSLAB-JUDGE ')
                                line_end = data.find(b'\n', end) if end >= 0 else -1
                                if line_end >= 0:
                                    cursor = line_end + 1
                    needle, text_input = actions[action_index]
                    prompt = data.find(needle, cursor) if cursor is not None else -1
                    if prompt >= 0:
                        try:
                            child.stdin.write(text_input)
                            child.stdin.flush()
                        except BrokenPipeError:
                            # 进程已经关闭输入。不要把未送达的 exit 记成成功。
                            shell_exit = False
                            continue
                        input_rows.append({'text': text_input.decode(), 'guest_offset': prompt,
                                           'after_offset': len(data)})
                        action_index += 1
                        cursor = len(data)
                time.sleep(0.05)
        except subprocess.TimeoutExpired:
            timed_out = True
            os.killpg(child.pid, signal.SIGKILL)
            child.wait()
        finally:
            if child.stdin:
                try:
                    child.stdin.close()
                except BrokenPipeError:
                    pass
    result = {'command': text, 'exit_code': child.returncode, 'timed_out': timed_out,
              'seconds': round(time.monotonic() - start, 3), 'log': str(target.relative_to(work)),
              'model_log': '/logs/' + target.name,
              'stdin': input_rows, 'shell_ready': cursor is not None}
    append(work / 'events.jsonl', {'event': 'verify-command' if verify else 'command', **result})
    output = target.read_text(errors='replace')
    return {**result, 'output': output if len(output) <= 16000 else output[:8000] + '\n[中间输出省略，请用行范围读取]\n' + output[-8000:]}


def verify(work, language, timeout):
    """同一份源码重建完整内核，原judge负责各测试用例的判定，随后检查正常交互。"""
    catalog = tomllib.loads((work / 'course/labs/catalog.toml').read_text())
    expected_cases = {row['id'] for row in catalog['cases']}
    build = command(work, language, 'make build', verify=True, timeout=120)
    if build['exit_code']:
        return {'passed': False, 'build': build}
    build.pop('output', None)
    arguments = ' '.join('--lab ' + str(row['id']) for row in catalog['experiments'])
    before = set((work / 'verify-build').glob('launch-*/summary.json'))
    run = command(work, language, 'python3 -B tools/judge.py ' + arguments +
                  ' --timeout ' + str(timeout), verify=True, timeout=timeout + 15,
                  shell_exit=True, smoke=True)
    files = sorted(set((work / 'verify-build').glob('launch-*/summary.json')) - before)
    summary = json.loads(files[-1].read_text()) if files else {}
    rows, records = summary.get('results', []), summary.get('records', [])
    # all汇总允许选做未运行；本次整课任务选做也必须实际通过。
    coverage = ({row['case_id'] for row in rows} == expected_cases
                and all(not row['coverage_missing'] for row in rows))
    output = (work / run['log']).read_bytes()
    problem = shell_error(output, run['stdin'])
    if problem is None and not summary.get('process', {}).get('guest_shutdown'):
        problem = '输入 exit 后没有收到客体关机通知'
    smoke_passed = problem is None
    passed = (run['exit_code'] == 0 and summary.get('passed') is True and coverage
              and all(row['status'] == 'PASS' for row in rows) and smoke_passed)
    run.pop('output', None)
    failures = [{key: row.get(key) for key in ('case_id', 'name', 'status', 'detail')}
                for row in rows if row['status'] != 'PASS']
    return {'passed': passed, 'build': build, 'run': run,
            'counts': summary.get('counts'), 'completion': summary.get('completion'),
            'records': len(records), 'coverage_complete': coverage, 'smoke_passed': smoke_passed,
            'smoke_error': problem,
            'failures': failures[:12], 'failure_count': len(failures),
            'summary': str(files[-1].relative_to(work)) if files else None}


def digest(path):
    with path.open('rb') as stream:
        return hashlib.file_digest(stream, 'sha256').hexdigest()


def measured_verify(work, state, args):
    """保存每次独立重建对应的源码和请求序号，避免后续修改覆盖首次达标版本。"""
    result = verify(work, args.language, args.judge_timeout)
    record = {'event': 'verification', 'turn': state['turn'], **result}
    if result.get('summary'):
        path = work / result['summary']
        record['summary_sha256'] = digest(path)
        folder = path.parent / 'source'
        shutil.copytree(work / 'course/kernel' / (args.language + '-kernel') / 'src',
                        folder, symlinks=True)
    append(work / 'events.jsonl', record)
    return result


def balance(key):
    request = urllib.request.Request('https://api.deepseek.com/user/balance',
                                     headers={'Authorization': 'Bearer ' + key})
    with urllib.request.urlopen(request, timeout=30) as response:
        data = json.load(response)
    return next(float(row['total_balance']) for row in data['balance_infos'] if row['currency'] == 'CNY')


SYSTEM = '''你是实现RV64操作系统内核的唯一编码agent。全部内核实现代码由你生成。
课程根为/course，当前目录为所选语言工程。src可写，框架/基础库/公开测试/判据只读。
用户程序源码与预编译输入在user和labs，三册教材有PDF和可按行查阅的txt。
没有reference输入、网络或人工中途帮助；不伪造输出，不改测试或判据。
直接完成一个完整内核，不按实验逐章交付，也不为单章另写临时内核。
先读src和公开头文件，就开始在src中编写完整内核；先得到可构建的实现，再逐项修复。
材料只围绕正在编写的代码按需查询，不在编码前通读教材、catalog或所有测试源码。
对接口细节有疑问时查对应规范；构建或验收失败时查真实日志与对应材料，然后继续改代码。
所有初始化由内核完成；正常内核主动调用实验一至十二全部测试入口，测试返回后进入正常shell。
第一次构建成功就调用verify；按全量结果中的具体失败修复，再调用verify，不逐实验切换验收。
同一内核始终保留全部测试入口。verify独立重建源码，用课程 judge 检查 catalog.toml 里的每个用例和全部必要记录，包括选做。随后输入命令，
实际运行editor保存、cat读回、rm删除及再次读取失败、mGBA八帧存档返回shell、exit正常结束。
只有全体验证通过才完成；按实际错误持续修复，不用弱桩或打印PASS替代功能。
shell工具可读写src和/notes，/logs和/evidence可只读查看真实构建/验收记录。
shell用于编辑、构建和定点诊断；普通tools/run.py到shell后会等待输入，不能靠等它超时完成验收。
verify自动提供正常输入并结束会话，应作为当轮最后一个工具调用；写一个文件不会自动触发测试。
可用/notes/PROGRESS.md保存模块接口与待办；对话接近上限时由你自动整理简短交接说明再继续。
中文注释解释关键状态、回滚和资源寿命。请直接操作，不以计划或完成声明结束任务。
'''


def context(state):
    # 验收结果已在工具返回中；初始消息保持稳定，后续历史才能复用请求前缀。
    user = state['task'] + '\n保存的交接摘要：\n' + state.get('memory', '尚无')
    return [{'role': 'system', 'content': SYSTEM}, {'role': 'user', 'content': user}] + [
        message for group in state['groups'] for message in group]


def compact_context(state):
    """同一模型整理显式事实，源码、日志和笔记始终保留。"""
    history = [{key: value for key, value in message.items() if key != 'reasoning_content'}
               for group in state['groups'] for message in group]
    facts = {'previous_summary': state.get('memory'),
             'verification': state.get('verification'), 'history': history}
    return [{'role': 'system', 'content': '你是同一编码agent的自动交接记录步骤。仅整理显式工作事实，'
             '不输出思维过程、不写内核代码。用简短中文记录已修改的文件和接口约定、尚未完成的工作、'
             '最近构建/运行错误及下一步具体动作。区分已经验证和仅计划，不重复抄写教材。'
             '这份记录将替代旧对话，请保留继续实现所需的地址、布局和关键发现。'
             '全文控制在1500字以内，最多15个项目。'},
            {'role': 'user', 'content': json.dumps(facts, ensure_ascii=False)}]


def request_model(key, payload, work, turn):
    """失败自动恢复属于冻结流程；不靠人转述错误，原始尝试全保留。"""
    raw = json.dumps(payload, ensure_ascii=False).encode()
    for attempt in range(3):
        append(work / 'requests.jsonl', {'turn': turn, 'retry': attempt, 'request': payload})
        request = urllib.request.Request(API, data=raw, headers={
            'Authorization': 'Bearer ' + key, 'Content-Type': 'application/json'})
        try:
            with urllib.request.urlopen(request, timeout=180) as response:
                reply = json.load(response)
            append(work / 'responses.jsonl', {'turn': turn, 'retry': attempt, 'response': reply})
            return reply, attempt > 0
        except (urllib.error.URLError, TimeoutError, json.JSONDecodeError) as error:
            append(work / 'events.jsonl', {'event': 'api-error', 'turn': turn, 'retry': attempt,
                                          'type': type(error).__name__, 'http_status': getattr(error, 'code', None),
                                          'usage_unknown': True})
            if getattr(error, 'code', None) in (400, 401, 402, 403) or attempt == 2:
                raise
            time.sleep(2 ** attempt)


def run(args):
    work = Path(args.work).resolve()
    key = os.environ.get('DEEPSEEK_PLATFORM_API_KEY')
    if not key:
        raise ValueError('启动前设置DEEPSEEK_PLATFORM_API_KEY；不要写进任务文本。')
    if not shutil.which('bwrap'):
        raise ValueError('需要Ubuntu的bubblewrap（bwrap）。')
    resuming = args.resume
    if resuming:
        frozen = work / 'harness.py'
        if Path(__file__).resolve() != frozen:
            os.execv(sys.executable, [sys.executable, str(frozen), '--work', str(work), '--resume'])
        state = json.loads((work / 'checkpoint.json').read_text())
        args = argparse.Namespace(**state['options'])
        # 原始响应先落盘、随后才写检查点；恢复时据账本重算已知用量。
        replies = [json.loads(line)['response'] for line in (work / 'responses.jsonl').read_text().splitlines()] if (work / 'responses.jsonl').exists() else []
        state['input_tokens'] = sum(row['usage']['prompt_tokens'] for row in replies)
        state['output_tokens'] = sum(row['usage']['completion_tokens'] for row in replies)
        state['last_prompt_tokens'] = replies[-1]['usage']['prompt_tokens'] if replies else 0
        state['cached_tokens'] = sum(row['usage'].get('prompt_cache_hit_tokens',
            row['usage'].get('prompt_tokens_details', {}).get('cached_tokens', 0)) for row in replies)
        state['known_usage_estimate_cny'] = ((state['input_tokens'] - state['cached_tokens']) * INPUT_PER_MILLION
            + state['cached_tokens'] * CACHED_PER_MILLION + state['output_tokens'] * OUTPUT_PER_MILLION) / 1e6
        if state.get('request_in_flight'):
            state['usage_unknown'] = True
            append(work / 'events.jsonl', {'event': 'interrupted-request', 'turn': state['turn'], 'usage_unknown': True})
        state['request_in_flight'] = False
        # 崩溃时可能已执行工具但尚未记录返回；不偷偷重放未知副作用。
        for group in state['groups']:
            answered = {message.get('tool_call_id') for message in group if message['role'] == 'tool'}
            for call in group[0].get('tool_calls') or []:
                if call['id'] not in answered:
                    group.append({'role': 'tool', 'tool_call_id': call['id'],
                                  'content': '进程中断，工具执行结果未知。先查看当前文件和日志再决定下一步。'})
        append(work / 'events.jsonl', {'event': 'resume', 'turn': state['turn']})
    else:
        starting_balance = balance(key)
        if starting_balance <= args.balance_floor_cny:
            raise ValueError('可用余额不足，尚未开始模型运行，不能作为性能基线。')
        project = prepare(Path(args.course).resolve(), work, args.language)
        shutil.copy2(__file__, work / 'harness.py')
        options = {name: str(value) if isinstance(value, Path) else value for name, value in vars(args).items()}
        # 公共声明随初始任务给出，省去模型反复查找同一组接口；仍不提供参考实现。
        headers = (sorted((project / 'include/oslab').glob('*.h')) if args.language == 'c' else
                   [project / name for name in ('lib/abi/src/lib.rs', 'lib/lab_api.rs', 'config/platform.rs')])
        task = (Path(args.task).read_text() + '\n完整功能规范：\n' +
                (work / 'course/docs/spec.txt').read_text() +
                '\n以下是本工程的公开接口，读后直接开始写src：\n') + '\n'.join(
            f'文件 {path.relative_to(project)}\n{path.read_text()}' for path in headers)
        state = {'options': options, 'task': task,
                 'turn': 0, 'groups': [],
                 'input_tokens': 0, 'output_tokens': 0, 'cached_tokens': 0,
                 'known_usage_estimate_cny': 0.0, 'usage_unknown': False,
                 'starting_balance_cny': starting_balance, 'balance_cny': starting_balance,
                 'started': time.time(), 'status': 'running', 'verification': None,
                 'memory': ''}
        write_json(work / 'run.json', {'model': MODEL, 'revision': REVISION, 'task': state['task'],
                   'task_sha256': digest(Path(args.task)), 'language': args.language,
                   'catalog_sha256': digest(work / 'course/labs/catalog.toml'),
                   'controller_sha256': digest(work / 'harness.py'),
                   'options': options, 'reference_inputs': False, 'program': 'harness.py',
                   'pricing_cny_per_million': {'input': INPUT_PER_MILLION,
                       'cached': CACHED_PER_MILLION, 'output': OUTPUT_PER_MILLION}})
    project = work / 'course/kernel' / (args.language + '-kernel')
    state['status'] = 'running'
    write_json(work / 'checkpoint.json', state)
    while state['turn'] < args.max_turns:
        if time.time() - state['started'] > args.max_hours * 3600:
            state['status'] = 'time_limit'
            break
        compacting = bool(state['groups']) and state.get('last_prompt_tokens', 0) >= args.context_tokens
        if compacting:
            payload = {'model': MODEL, 'messages': compact_context(state),
                       'max_tokens': 4096, 'thinking': {'type': 'disabled'}}
        else:
            payload = {'model': MODEL, 'messages': context(state),
                       'tools': [TOOL, VERIFY_TOOL], 'max_tokens': args.max_tokens,
                       'thinking': {'type': args.thinking}}
        # 用上轮实际token数，加一轮输出与工具反馈预留；UTF-8字节数会严重高估中文请求。
        prompt_estimate = (state.get('last_prompt_tokens', len(json.dumps(payload, ensure_ascii=False)))
                           + args.max_tokens + 16000)
        reserve = (prompt_estimate * INPUT_PER_MILLION
                   + payload['max_tokens'] * OUTPUT_PER_MILLION) / 1e6
        try:
            state['balance_cny'] = balance(key)
            spent = state['known_usage_estimate_cny']
            if spent + reserve > args.budget_cny or state['balance_cny'] - reserve < args.balance_floor_cny:
                state['status'] = 'budget'
                break
            state['turn'] += 1
            state['request_in_flight'] = True
            write_json(work / 'checkpoint.json', state)
            reply, retried = request_model(key, payload, work, state['turn'])
            state['usage_unknown'] |= retried
        except (urllib.error.URLError, TimeoutError, json.JSONDecodeError) as error:
            state['usage_unknown'] = True
            state['status'] = 'api_error'
            append(work / 'events.jsonl', {'event': 'stopped', 'reason': 'api_error',
                                          'type': type(error).__name__})
            break
        usage = reply['usage']
        state['request_in_flight'] = False
        prompt, output = usage['prompt_tokens'], usage['completion_tokens']
        state['last_prompt_tokens'] = prompt
        cached = usage.get('prompt_cache_hit_tokens', usage.get('prompt_tokens_details', {}).get('cached_tokens', 0))
        state['input_tokens'] += prompt
        state['output_tokens'] += output
        state['cached_tokens'] += cached
        state['known_usage_estimate_cny'] += ((prompt - cached) * INPUT_PER_MILLION
                                             + cached * CACHED_PER_MILLION + output * OUTPUT_PER_MILLION) / 1e6
        # 用真实 usage 核算。超出上限的响应不能继续驱动工具。
        if state['known_usage_estimate_cny'] > args.budget_cny:
            state['status'] = 'budget'
            break
        if time.time() - state['started'] > args.max_hours * 3600:
            state['status'] = 'time_limit'
            break
        if compacting:
            memory = reply['choices'][0]['message'].get('content')
            if not memory:
                raise ValueError('模型未返回可用的交接摘要；原始记录已保留。')
            memory += '\n最近独立整体验收：' + json.dumps(state.get('verification'), ensure_ascii=False)
            state['memory'] = memory
            (work / 'notes/AUTO_STATE.md').write_text(memory + '\n')
            state['groups'] = []
            append(work / 'events.jsonl', {'event': 'context-compacted', 'turn': state['turn'], 'summary': 'notes/AUTO_STATE.md'})
            write_json(work / 'checkpoint.json', state)
            print('CONTEXT SAVED', flush=True)
            continue
        group = [reply['choices'][0]['message']]
        state['groups'].append(group)
        write_json(work / 'checkpoint.json', state)
        print(f"turn={state['turn']} input={state['input_tokens']} "
              f"output={state['output_tokens']} estimate_cny={state['known_usage_estimate_cny']:.5f} "
              f"balance_cny={state['balance_cny']:.2f}", flush=True)
        current_result = None
        calls = group[0].get('tool_calls') or []
        for call in calls:
            if time.time() - state['started'] > args.max_hours * 3600:
                state['status'] = 'time_limit'
                break
            try:
                values = json.loads(call['function']['arguments'])
                name = call['function']['name']
                if name == 'shell':
                    elf = work / 'model-build/kernel.elf'
                    before_build = elf.stat().st_mtime_ns if elf.exists() else None
                    value = command(work, args.language, values['command'],
                                    max(1, min(int(values.get('timeout', 60)), 300)))
                    # 构建出新ELF就验收，避免一直自行运行而漏掉最终verify。
                    if value['exit_code'] == 0 and elf.exists() and elf.stat().st_mtime_ns != before_build:
                        current_result = measured_verify(work, state, args)
                        value['verification'] = current_result
                elif name == 'verify':
                    value = measured_verify(work, state, args)
                    current_result = value
                else:
                    raise ValueError('未知工具')
            except (OSError, ValueError, KeyError, TypeError, subprocess.SubprocessError) as error:
                value = {'error': str(error)}
            group.append({'role': 'tool', 'tool_call_id': call['id'],
                          'content': json.dumps(value, ensure_ascii=False)})
            write_json(work / 'checkpoint.json', state)
            if current_result is not None and current_result['passed']:
                break
        if not calls and reply['choices'][0].get('finish_reason') == 'length':
            group.append({'role': 'user', 'content': '本轮输出达到上限，尚未形成完整操作；请继续，分成较小的文件修改和工具调用。'})
        elif not calls:
            current_result = measured_verify(work, state, args)
            group.append({'role': 'user', 'content': '整体验收结果，请按真实失败继续：' +
                          json.dumps(current_result, ensure_ascii=False)})
        if current_result is not None:
            state['verification'] = current_result
            if current_result['passed']:
                state['status'] = 'passed'
                write_json(work / 'checkpoint.json', state)
                break
        write_json(work / 'checkpoint.json', state)
    if state['status'] == 'running':
        state['status'] = 'max_turns'
    # 预算或轮次耗尽时，最后一次编辑不一定触发过构建。独立验收不再请求模型。
    if state['status'] in ('max_turns', 'time_limit', 'budget') and state['turn']:
        state['verification'] = measured_verify(work, state, args)
        if state['verification']['passed']:
            state['status'] = 'passed'
    try:
        state['balance_cny'] = balance(key)
    except (urllib.error.URLError, TimeoutError, json.JSONDecodeError):
        pass
    state['finished'] = time.time()
    write_json(work / 'checkpoint.json', state)
    result = {name: state[name] for name in ('status', 'turn', 'input_tokens', 'output_tokens',
              'cached_tokens', 'known_usage_estimate_cny', 'usage_unknown', 'starting_balance_cny',
              'balance_cny', 'started', 'finished', 'verification')}
    result['source'] = str(project / 'src')
    write_json(work / 'result.json', result)
    print(json.dumps({name: value for name, value in result.items() if name != 'verification'},
                     ensure_ascii=False, indent=2), flush=True)
    return 0 if state['status'] == 'passed' else 1


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--course', type=Path, default=Path(__file__).resolve().parents[2])
    parser.add_argument('--work', type=Path, required=True, help='新的持久目录，不能已存在')
    parser.add_argument('--task', type=Path, default=Path(__file__).with_name('full-course.txt'))
    parser.add_argument('--language', choices=('c', 'rust'), default='c')
    parser.add_argument('--max-turns', type=int, default=1000)
    parser.add_argument('--max-tokens', type=int, default=32768)
    parser.add_argument('--thinking', choices=('enabled', 'disabled'), default='enabled')
    parser.add_argument('--budget-cny', type=float, default=14.0)
    parser.add_argument('--balance-floor-cny', type=float, default=1.5)
    parser.add_argument('--context-tokens', type=int, default=800000)
    parser.add_argument('--max-hours', type=float, default=8)
    parser.add_argument('--judge-timeout', type=int, default=240)
    parser.add_argument('--resume', action='store_true', help='使用工作区冻结的harness和既有自动状态恢复')
    args = parser.parse_args()
    if (args.max_turns < 1 or
            args.max_tokens < 1 or args.budget_cny <= 0 or args.max_hours <= 0 or
            args.context_tokens < 1000 or args.balance_floor_cny < 0 or args.judge_timeout < 1):
        parser.error('轮次、token、预算、时间上限须为正数；上下文至少1000 token，余额下限不能为负。')
    try:
        return run(args)
    except (OSError, ValueError, subprocess.SubprocessError) as error:
        print('harness: ' + str(error))
        return 2


if __name__ == '__main__':
    raise SystemExit(main())
