#!/usr/bin/env python3
"""离线核对 Track 2 用量与原课程判定，生成同语言基线或复算性能分。

只读取记录，不执行学生程序。身份、无人干预、是否采用指定模型须由助教复核原始材料。
"""
from __future__ import annotations

import argparse
from datetime import datetime, timezone
from fractions import Fraction
import hashlib
import json
from pathlib import Path
import tomllib

HERE = Path(__file__).resolve().parent
CATALOG = HERE.parents[1] / 'labs/catalog.toml'
MODEL = 'deepseek-flash'
REVISION = 'DeepSeek-V4.1-Flash-1214'
# 12 月 18 日开跑时冻结的程序。此后仅给显式 verify 补记了快照，
# 原始程序和日志仍按开跑时的字节校验，不能用新版源码替换原始证据。
DEC18_CONTROLLER = 'a143dfa6a85a14ddae8eeb208b13a849263fc8b8ea01b1fdfa474faa2daf9d72'


def check(condition, message):
    if not condition:
        raise ValueError(message)


def sha(path):
    return hashlib.sha256(path.read_bytes()).hexdigest()


def load(path):
    return json.loads(path.read_text(encoding='utf-8'))


def rows(path):
    with path.open(encoding='utf-8') as stream:
        for line in stream:
            yield json.loads(line)


def integer(value, name):
    check(type(value) is int and value >= 0, f'{name} 须为非负整数')
    return value


def course_cases():
    """只使用评阅方课程目录中的原始分值，按同一版本所需阶段和变体核对。"""
    cases = {}
    for item in tomllib.loads(CATALOG.read_text())['cases']:
        if item['requirement'] != 'required':
            continue
        pairs = {(v or 'default', phase) for phase in item['phases']
                 for v in item.get('variants_by_phase', {}).get(phase, item['variants'])}
        cases[item['id']] = Fraction(item['points']), pairs
    check(len(cases) == 120 and sum(v[0] for v in cases.values()) == 85,
          '当前课程用例与本期 120 项、85 原分的规则不符')
    return cases


def points(summary, cases):
    """只计本次各个实际通过的完整用例，不合并不同构建或不同运行的记录。"""
    passed = {}
    seen = set()
    for row in summary['results']:
        name = row['case_id']
        if name not in cases:
            continue
        check(name not in seen, '同一运行中用例编号重复')
        seen.add(name)
        value, expected = cases[name]
        if (row['status'] != 'PASS' or row['complete'] is not True
                or row['coverage_missing'] or row['coverage_failed']):
            continue
        got = {(r['variant'], r['phase']) for r in row['records']
               if r['case_id'] == name and r['status'] == 'PASS'}
        if expected <= got and Fraction(row['earned_points']) == value:
            passed[name] = value
    check(seen == cases.keys(), '请使用独立重建后覆盖全部基础用例的评测结果')
    return len(passed), sum(passed.values(), Fraction())


def performance(reference, units, earned):
    """返回精确分数。与基线相等时 59，严格超过才进入 60 分以上区间。"""
    check(integer(reference, '参考用量') > 0 and integer(units, '本次用量') > 0, '标准用量须为正')
    check(0 <= earned <= 85, '基础原分须在 0 至 85 之间')
    ratio = Fraction(reference, units)
    efficiency = 59 * ratio if ratio <= 1 else min(Fraction(100), 60 + 80 * (ratio - 1))
    return ratio, efficiency * earned / 85


def usage_ledger(work, result):
    """逐次累计，保留每次响应的前缀和。思考 token 已含在 completion_tokens 中。"""
    ledger = [(0, 0, 0)]
    inputs = outputs = hits = 0
    for row in rows(work / 'responses.jsonl'):
        check(integer(row['turn'], '请求序号') == len(ledger), '请求序号缺失或重复')
        reply = row['response']
        check(reply['model'] == MODEL, '模型与统一接口不符')
        use = reply['usage']
        p = integer(use['prompt_tokens'], '输入')
        c = integer(use['completion_tokens'], '输出')
        h = integer(use.get('prompt_cache_hit_tokens',
                            use.get('prompt_tokens_details', {}).get('cached_tokens')), '缓存命中')
        check(h <= p and use.get('total_tokens', p + c) == p + c, '用量字段矛盾')
        inputs += p
        outputs += c
        hits += h
        ledger.append((inputs, outputs, hits))
    check(result['usage_unknown'] is False, '存在未核实的请求用量，不能按零计算')
    check(0 < len(ledger)-1 == integer(result['turn'], '请求数') <= 1000, '请求数与回执不符或超限')
    totals = tuple(integer(result[k], k) for k in ('input_tokens', 'output_tokens', 'cached_tokens'))
    check(ledger[-1] == totals,
          '原始回执与整轮用量不符')
    # 单位为百万分之一元。缓存仅影响预算，不折减性能分的标准用量。
    cost = 2 * (inputs - hits) + Fraction(hits, 25) + 8 * outputs
    check(cost <= 14_000_000, '超过 14 元折算预算，需复核截止时点')
    return ledger, float(cost / 1_000_000)


def measure(work, publish=False):
    """读取归档解压目录。基线必须由指定参考程序从空工程实际达到目标。"""
    run, result = load(work / 'run.json'), load(work / 'result.json')
    check(run['language'] in ('c', 'rust'), '语言必须是 c 或 rust')
    check(run['model'] == MODEL and run['revision'] == REVISION, '模型或版本不符')
    check(run['catalog_sha256'] == sha(CATALOG) and run['task_sha256'] == sha(HERE/'full-course.txt'),
          '测试目录或初始任务版本不符')
    check(run['reference_inputs'] is False, '正式运行不允许输入参考实现')
    if publish:
        check(run['controller_sha256'] == sha(work/'harness.py')
              and run['controller_sha256'] in (sha(HERE/'run.py'), DEC18_CONTROLLER),
              '发布基线须用同版参考程序')
    check(result['status'] in ('passed', 'budget', 'time_limit', 'max_turns', 'finished'),
          '运行异常或尚未结束')
    start, end = result['started'], result['finished']
    check(0 <= start <= end < 253402300800, '运行时间无效')
    duration = end - start
    if duration > 8 * 3600:
        check(0 <= result.get('active_seconds', -1) <= 8 * 3600,
              '超时，需复核扣除故障暂停和末次独立验收后的有效时长')
    ledger, cost = usage_ledger(work, result)
    cases = course_cases()
    chosen = None
    previous = 0
    for event in rows(work / 'events.jsonl'):
        if event['event'] != 'verification':
            continue
        turn = integer(event['turn'], '验收请求序号')
        check(0 < turn < len(ledger) and turn >= previous, '验收与模型请求次序不符')
        previous = turn
        if event['build']['exit_code'] != 0:
            check(not event.get('summary'), '构建失败后不能沿用旧内核')
            snapshot = (turn, 0, Fraction(), None)
        else:
            check(event.get('summary'), '构建成功但缺少本次评测记录')
            path = (work / event['summary']).resolve()
            check(path.is_relative_to(work.resolve()) and path.name == 'summary.json',
                  '评测记录路径必须位于本次运行目录内')
            check(sha(path) == event['summary_sha256'], '评测文件与原始记录不一致')
            count, earned = points(load(path), cases)
            snapshot = (turn, count, earned, event['summary_sha256'])
        if chosen is None or chosen[1] != len(cases):
            chosen = snapshot
            measured_at = event.get('timestamp')
    check(chosen is not None, '缺少独立重建记录')
    turn, count, earned, summary_hash = chosen
    if count < len(cases):
        check(not publish, '参考程序尚未完成全部基础用例，不能发布基线')
        check(turn == len(ledger)-1, '未完成时须使用最后一次请求后的独立重建')
    p, c, h = ledger[turn]
    check(p + 4*c > 0, '标准用量为零')
    meta = dict(language=run['language'], model=MODEL, revision=REVISION,
                catalog_sha256=run['catalog_sha256'], task_sha256=run['task_sha256'],
                controller_sha256=run['controller_sha256'], summary_sha256=summary_hash,
                turn=turn, prompt_tokens=p, completion_tokens=c, cached_tokens=h,
                units=p+4*c, passed=count, earned=str(earned), total_turns=len(ledger)-1,
                total_estimate_cny=cost, elapsed_seconds=duration, stop=result['status'])
    if publish:
        meta.update(started_utc=datetime.fromtimestamp(start, timezone.utc).isoformat(),
                    finished_utc=datetime.fromtimestamp(end, timezone.utc).isoformat(),
                    total_prompt_tokens=ledger[-1][0], total_completion_tokens=ledger[-1][1],
                    total_cached_tokens=ledger[-1][2])
        if measured_at is not None:
            check(start <= measured_at <= end, '首次完成时间超出运行范围')
            meta['measurement_seconds'] = measured_at - start
    return meta


def grade(data, baseline):
    for field in ['language', 'model', 'revision', 'catalog_sha256', 'task_sha256']:
        check(data[field] == baseline[field], f'与基线不匹配的字段 {field}')
    check(baseline['controller_sha256'] in (sha(HERE/'run.py'), DEC18_CONTROLLER), '参考程序与基线不匹配')
    check(baseline['passed'] == 120 and baseline['earned'] == '85'
          and baseline['units'] == baseline['prompt_tokens'] + 4*baseline['completion_tokens'],
          '参考基线不完整')
    ratio, score = performance(baseline['units'], data['units'], Fraction(data['earned']))
    return dict(data, reference_units=baseline['units'], ratio=float(ratio),
                score_exact=str(score), score=float(score), contribution=float(score/10))


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('work', type=Path, help='已结束的单次运行目录')
    mode = parser.add_mutually_exclusive_group(required=True)
    mode.add_argument('--publish', action='store_true', help='从参考运行提取可发布基线')
    mode.add_argument('--baseline', type=Path, help='由课程组提供的同语言基线 JSON')
    parser.add_argument('--output', type=Path, help='新建结果，不覆盖已有文件')
    args = parser.parse_args()
    try:
        data = measure(args.work, args.publish)
        if args.baseline:
            data = grade(data, load(args.baseline))
        text = json.dumps(data, ensure_ascii=False, indent=2, allow_nan=False)
        if args.output:
            with args.output.open('x', encoding='utf-8') as f:
                f.write(text + '\n')
        print(text)
    except (OSError, ValueError, KeyError, TypeError, AttributeError, ZeroDivisionError) as exc:
        parser.exit(2, f'待核，未生成分数或基线。{exc}\n')


if __name__ == '__main__':
    main()
