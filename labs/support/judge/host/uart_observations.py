"""对照 catalog 中的输入步骤，检查两次输入之间的串口记录。"""
from pathlib import Path
import sys
sys.path.insert(0,str(Path(__file__).resolve().parents[3]/"tools"))
import json
import re
from course_catalog import descriptor, catalog, load
from terminal_screen import frames, matches
from judge_results import byte_difference


class OracleError(ValueError):
    pass


def content(spec: dict) -> bytes:
    if set(spec) == {'hex'}:
        return bytes.fromhex(spec['hex'])
    if set(spec) in ({'repeat_hex', 'repeat_count'}, {'prefix_hex', 'repeat_hex', 'repeat_count'}):
        if type(spec['repeat_count']) is not int or not 0 <= spec['repeat_count'] <= load()['terminal']['max_file_bytes']:
            raise OracleError('文件字节重复次数非法')
        unit = bytes.fromhex(spec['repeat_hex'])
        if len(unit) != 1:
            raise OracleError('重复内容必须是单个文件字节')
        return bytes.fromhex(spec.get('prefix_hex', '')) + unit * spec['repeat_count']
    raise OracleError('无法识别精确文件内容规则')


def load_scenario(group, variant='roundtrip'):
    data = descriptor(group)['scenario']
    return {**data['variants'][variant], 'case_id': data['case_id'], 'variant': variant}

def verify_inputs(scenario: dict, injections: list[dict], transcript: bytes) -> None:
    steps = scenario['steps']
    if len(injections) != len(steps):
        raise OracleError('实际串口输入次数与场景步骤数不同')
    previous_matched = previous_observed = 0
    for index, (step, sent) in enumerate(zip(steps, injections, strict=True)):
        matched = sent.get('matched_guest_offset')
        observed = sent.get('host_observed_guest_offset')
        marker = step['expect'].encode()
        if (sent.get('step') != index or sent.get('send_hex') != step['uart_input_hex']
                or type(matched) is not int or type(observed) is not int
                or not previous_observed <= matched - len(marker) < matched <= observed <= len(transcript)
                or matched <= previous_matched
                or transcript[matched - len(marker):matched] != marker):
            raise OracleError(f"实际输出提示或输入内容不匹配，步骤：{step['id']}")
        previous_matched, previous_observed = matched, observed


def verify_terminal(scenario: dict, transcript: bytes, injections: list[dict]) -> dict:
    verify_inputs(scenario, injections, transcript)
    checked = []
    for index, step in enumerate(scenario['steps'][:-1]):
        start = injections[index]['host_observed_guest_offset']
        end = injections[index + 1]['matched_guest_offset']
        response = transcript[start:end]
        if 'expected_stdout_hex' in step or 'expected_stdout' in step:
            expected = (bytes.fromhex(step['expected_stdout_hex']) if 'expected_stdout_hex' in step
                        else content(step['expected_stdout']))
            # 这些场景从shell提示后输入ASCII命令和LF；逐字回显及提交换行
            # 先于cat输出。明确比较完整区间，文件本身的换行和额外字节都保留。
            echo = bytes.fromhex(step['uart_input_hex'])
            prompt = load()['terminal']['prompt'].encode()
            if not response.startswith(echo):
                diff = byte_difference(echo, response[:len(echo)])
                raise OracleError(f"{step['id']} 的命令回显在{diff}")
            if not response.endswith(prompt) or len(response) < len(echo) + len(prompt):
                raise OracleError(f"{step['id']} 的 cat 输出后缺少 shell 提示符")
            diff = byte_difference(expected, response[len(echo):-len(prompt)])
            if diff:
                raise OracleError(f"{step['id']} 的文件输出在{diff}")
            checked.append({'step': step['id'], 'bytes': len(expected), 'kind': 'cat-exact'})
        if 'expected_diagnostic' in scenario['steps'][index + 1]:
            diagnostic = scenario['steps'][index + 1]['expected_diagnostic'].encode()
            if not response.endswith(diagnostic + load()['terminal']['prompt'].encode()):
                raise OracleError(f"{step['id']}: 编辑器退出后未恢复预期终端提示")
            if bytes.fromhex(load()['terminal']['alternate_screen_exit_hex']) not in response:
                raise OracleError(f"{step['id']}: 编辑器退出时未离开备用屏幕")
        if step.get('screens'):
            # 参数范围只取本次操作之后、下次注入之前已完成的帧，不能借先前画面。
            try:
                snapshots = frames(transcript[:end])
            except ValueError as error:
                raise OracleError(f"{step['id']}: 实际ANSI终端画面格式错误：{error}") from error
            snapshots = [frame for frame in snapshots if start < frame['offset'] <= end]
            position = 0
            for want in step['screens']:
                found = next((i for i in range(position, len(snapshots))
                              if matches(snapshots[i], want)), None)
                if found is None:
                    raise OracleError(f"{step['id']}: 未按顺序出现预期的完整终端画面：{want}")
                position = found + 1
            checked.append({'step': step['id'], 'kind': 'screen', 'frames': len(snapshots)})
    return {'case_id': scenario['case_id'], 'variant': scenario['variant'],
            'classification': 'BYTE_AND_SCREEN_ORACLE_PASS', 'checks': checked,
            'target_evidence': 'ACTUAL_UART_INJECTION_INTERVALS'}


def shell_diagnostics(output):
    return re.findall(rb'shell: [^\n]*(?:\n|\Z)', output)


def recovery_scenario(case_id):
    case = next(c for c in load()['cases'] if c['id'] == case_id)
    policy = descriptor(case['group'])['observation']
    return case, [case['command'].encode() + b'\n', policy['followup'].encode(),
                  policy['exit'].encode()]


def verify_recovery(case_id, output, injections):
    case, commands = recovery_scenario(case_id)
    policy = descriptor(case['group'])['observation']
    prompt = policy['prompt'].encode()
    verify_commands(output, injections, policy['prompt'], [cmd.decode() for cmd in commands])
    if output.count(prompt) != policy['prompt_count']:
        raise OracleError(f"三条命令应各有一个提示符，实际看到 {output.count(prompt)} 个")

    def response(index):
        start = injections[index]['host_observed_guest_offset']
        end = injections[index + 1]['matched_guest_offset'] - len(prompt)
        return output[start:end]

    if case['kind'] == 'spawn-failure':
        expected = policy['spawn_errors'][case['expected_errno']]
    else:
        expected = policy['trap_diagnostic']
    if (shell_diagnostics(output) != [expected.encode()] or
            expected.encode() not in response(0)):
        raise OracleError(f"执行 {case['command']} 后应看到一次 {expected.strip()}")
    missing = policy['cat_diagnostic'].encode()
    if output.count(missing) != 1 or missing not in response(1):
        raise OracleError('第二条命令 cat 应报告文件不存在，然后回到提示符')
    if any(value.encode() in output for value in policy['forbidden']):
        raise OracleError('shell 收到了错误的完成记录，或读取标准输入时出错')


def verify_progress(case_id, transcript, injections):
    definition = next(g for g in load()['groups']
                      if g.get('observation', {}).get('kind') == 'ordered-progress')
    scene = definition['scenario']
    policy = definition['observation']
    if case_id != scene['case_id']:
        raise ValueError('并发用例编号与输入不符')
    verify_inputs(scene, injections, transcript)
    problem = re.search(rb'CONCURRENT ERROR ([^\r\n]+)', transcript)
    if problem:
        raise OracleError(problem[1][:256].decode(errors='replace'))
    positions = {}
    for marker in policy['markers']:
        raw = marker.encode()
        count = transcript.count(raw)
        if count != 1:
            raise ValueError(f'{marker.strip()} 应出现一次，串口记录中有 {count} 次')
        positions[marker] = transcript.index(raw)
    for first, second in scene['required_relations']:
        if positions[first] >= positions[second]:
            raise ValueError(
                f'{first.strip()} 应早于 {second.strip()}。'
                f'两行实际从第 {positions[first] + 1} 和第 {positions[second] + 1} 字节开始'
            )
    prompt = policy['prompt'].encode()
    start = injections[0]['host_observed_guest_offset']
    end = injections[-1]['matched_guest_offset'] - len(prompt)
    if (transcript.count(prompt) != policy['prompt_count'] or
            any(not start <= pos < end for pos in positions.values())):
        raise ValueError('应在 concurrent-run 与第二个 shell 提示符之间看到两程序的全部输出')


def verify_commands(output, injections, prompt, commands):
    """逐条检查等到提示符后才输入的命令。"""
    steps = [
        {'id': command.strip(), 'expect': prompt, 'uart_input_hex': command.encode().hex()}
        for command in commands
    ]
    verify_inputs({'steps': steps}, injections, output)


def verify_recovery_after_load(policy, output, injections):
    prompt = policy['prompt'].encode()
    # shell 可以在容量复测之前或之后输出第一条提示符。
    body = output.removeprefix(prompt)
    prompts = body.split(prompt)
    failure = policy['spawn_errors']['ENOENT'].encode()
    missing = policy['missing_file'].encode()
    if len(prompts) != 3:
        raise OracleError(f'最后两条命令后应各有一个提示符，实际共 {len(prompts) - 1} 个')
    if shell_diagnostics(body) != [failure] or failure not in prompts[0]:
        raise OracleError('找不到程序时，shell 应报告 -2，再显示提示符')
    if body.count(missing) != 1 or missing not in prompts[1]:
        raise OracleError('下一条 cat 命令应报告文件不存在，然后回到提示符')
    verify_commands(output, injections, policy['prompt'], policy['recovery_inputs'])


def verify_child_records(policy, output, injections):
    """一轮有一个父任务。每个子任务先输出结束标记，随后父任务报告它的任务号。"""
    runs, cycles = policy['runs'], policy['cycles']
    commands = [
        f'soak-{lang} {run}\n'
        for lang in policy['command_languages']
        for run in range(runs)
    ]
    # 单跑时第一条直接送入的命令是 soak-c 0。整组先占满空闲页，等 rm 启动失败。
    errors = shell_diagnostics(output)
    raw_status = policy['enomem_diagnostic'].encode()
    if errors or raw_status in output:
        failure = policy['spawn_errors']['ENOMEM'].encode()
        first = output.split(policy['prompt'].encode(), 1)[0]
        if (errors != [failure] or output.count(raw_status) != 1 or
                not 0 <= first.find(raw_status) < first.find(failure)):
            raise OracleError('申请完空闲页后，首次启动应失败一次，返回值与提示都应为 -12')
    verify_commands(output, injections, policy['prompt'], commands if errors else commands[1:])

    rows = list(re.finditer(policy['record_pattern'].encode(), output, re.M))
    terminals = list(re.finditer(re.escape(policy['terminal'].encode()), output))
    for name, count in (('任务号', len(rows)), ('子任务结束标记', len(terminals))):
        if count != policy['records']:
            raise OracleError(f"{name}应有 {policy['records']} 条，实际 {count} 条")

    seen = {}
    index = previous = 0
    for language in policy['languages']:
        for run in range(runs):
            command = f'soak-{language.lower()} {run}'
            for cycle in range(cycles):
                row, terminal = rows[index], terminals[index]
                index += 1
                where = f'{command} 第 {cycle + 1} 次启动'
                if not previous <= terminal.start() < terminal.end() <= row.start():
                    raise OracleError(f'{where}，应先看到该子任务的结束标记，再看到它的任务号')
                lang, actual_run, actual_cycle, raw_id = row.groups()
                if (lang, int(actual_run), int(actual_cycle)) != (language.encode(), run, cycle):
                    raise OracleError(f'{where}，轮次或序号不符，读到 {row[0][:96].decode()}')
                task_id = int(raw_id)
                if not 0 < task_id < 1 << 63:
                    raise OracleError(f'{where}，任务号超出了正的 64 位有符号整数范围')
                if task_id in seen:
                    raise OracleError(f'{where} 重用了任务号 {task_id}，上一次是 {seen[task_id]}')
                seen[task_id] = where
                previous = row.end()
            marker = policy['owner_pattern'].format(language=language, run=run, cycles=cycles).encode()
            if output.count(marker) != 1 or output.find(marker) < previous:
                raise OracleError(f'{command} 应在收齐 {cycles} 条通知并删除队列后给出一次汇总')
            previous = output.index(marker) + len(marker)


def verify_records(case_id, output, injections, *, window_index=1):
    row = next(r for r in load()['cases'] if r['id'] == case_id)
    policy = descriptor(row['group'])['observation']
    if re.search(policy['forbidden_pattern'].encode(), output):
        raise OracleError('运行记录中出现了程序失败、非法完成通知或输入错误')
    if window_index == 1:
        verify_child_records(policy, output, injections)
    elif window_index == 2:
        verify_recovery_after_load(policy, output, injections)
    else:
        raise OracleError(f'这项检查只有两段输出，收到第 {window_index} 段')


def verify(directory, oracle, variant, transcript, start, case_id, *, window_index):
    definition=next(g for g in load()['groups'] if g['id'].rsplit('/',1)[-1]==oracle)
    policy=definition['observation']
    events=json.loads((Path(directory)/'input-events.json').read_text())['events']
    injections=[]
    for event in events:
        if event.get('source')!='course-uart-after':continue
        position=event['matched_guest_offset']
        if start<=position<start+len(transcript):
            injections.append({'step':len(injections),'send_hex':event['hex'],
                'matched_guest_offset':position+len(bytes.fromhex(event['after_hex']))-start,
                'host_observed_guest_offset':event['host_observed_guest_offset']-start})
    kind=policy['kind']
    if kind=='terminal-session':verify_terminal(load_scenario(definition['id'],variant),transcript,injections)
    elif kind=='prompt-recovery':verify_recovery(case_id,transcript,injections)
    elif kind=='ordered-progress':verify_progress(case_id,transcript,injections)
    elif kind=='records-session':
        verify_records(case_id, transcript, injections, window_index=window_index)
    else:raise ValueError('未登记UART证据类型：'+kind)
