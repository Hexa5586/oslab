"""读取唯一公开catalog；构建目录采用模块内artifacts约定。"""
from __future__ import annotations
from pathlib import Path
import re
import tomllib
from fractions import Fraction
from functools import lru_cache
TESTCASE=Path(__file__).resolve().parents[1]

def load(*, tests_root: Path = TESTCASE) -> dict:
    path = Path(tests_root).resolve() / "catalog.toml"
    stat = path.stat()
    return _load(path, stat.st_mtime_ns, stat.st_size)


@lru_cache(maxsize=8)
def _load(path: Path, mtime: int, size: int) -> dict:
    """一个公开文本拥有全部judge事实。"""
    data = tomllib.loads(path.read_text())
    if data.get("schema_version") != 1:
        raise ValueError("未知公开测试目录版本")
    groups = data.get("groups", [])
    cases = data.get("cases", [])
    keys = [g["id"] for g in groups]
    ids = [r["id"] for r in cases]
    if not groups or len(keys) != len(set(keys)) or len(ids) != len(set(ids)):
        raise ValueError("公开组或case身份重复/缺失")
    if any(r["group"] not in keys for r in cases):
        raise ValueError("case所属组未登记")
    for row in cases:
        if Fraction(row["points"]) < 0:
            raise ValueError("case分值不能为负数：" + row["id"])
        for key in ("phases", "variants"):
            values = row[key]
            if not values or len(values) != len(set(values)):
                raise ValueError("case阶段/变体缺失或重复：" + row["id"])
        sets = row.get("required_checks_by_phase", {"all": row.get("required_checks")})
        if any(not checks or len(checks) != len(set(checks)) for checks in sets.values()):
            raise ValueError("case完整check集合缺失或重复：" + row["id"])
        for phase in row['phases']:
            required = row.get('required_checks_by_phase', {}).get(phase, row.get('required_checks'))
            for variant in row.get('variants_by_phase', {}).get(phase, row['variants']):
                checks = [c for c in row['checks'] if c['phase']==phase and c['variant']==variant]
                ids = [c['id'] for c in checks]
                if len(ids)!=len(set(ids)) or set(ids)!=set(required):
                    raise ValueError('逐阶段/变体check描述与必需集合冲突：'+row['id'])
                for check in checks:
                    if (not check.get('label') or check['kind'] not in ('value','measured-equality','sequence') or
                            check['kind']=='value' and type(check.get('expected')) not in (str,int,bool)):
                        raise ValueError('check期望或事实类型无效：'+row['id']+'/'+check['id'])
                    if check['kind']=='sequence' and (not check.get('expected_sequence') or any(type(v)is not int for v in check['expected_sequence'])):
                        raise ValueError('逐次预期序列无效：'+row['id'])
    return data


def expanded_checks(row):
    """有限序列展开成普通逐次check；wire没有另一套序列协议。"""
    result=[]
    for check in row['checks']:
        if check['kind']!='sequence':
            result.append(check)
            continue
        result.append({**check,'kind':'value','expected':1})
        result.extend({**check,'id':check['id']+'.'+str(index+1), 'kind':'value','expected':value,
                       'label':check['label']+'（第'+str(index+1)+'次）'}
                      for index,value in enumerate(check['expected_sequence']))
    return result


def descriptor(group, *, tests_root: Path = TESTCASE) -> dict:
    root = Path(tests_root).resolve()
    value = str(group)
    if isinstance(group, Path):
        value = group.resolve().relative_to(root).as_posix()
    matches = [g for g in load(tests_root=root)["groups"]
               if value in (g["id"], g["module"])]
    if len(matches) != 1:
        raise ValueError("公开组不存在或不唯一：" + value)
    return matches[0]


def scenario(group, *, tests_root: Path = TESTCASE) -> dict:
    return descriptor(group, tests_root=tests_root)["scenario"]


def catalog(path, *, tests_root: Path = TESTCASE) -> list[dict]:
    root = Path(tests_root).resolve()
    group = descriptor(path, tests_root=root)
    module = root / group["module"]
    rows = []
    for case in load(tests_root=root)["cases"]:
        if case["group"] != group["id"]:
            continue
        row = {**case, "lab": group["lab"], "group_name": group["id"],
               "group": module, "manifest": root / "catalog.toml",
               "artifacts": module / "artifacts",
               "execution_scope": group.get("execution_scope", "direct"),
               "display": case.get("display", case["id"]),
               "name": case.get("name", case.get("title", case["id"])),
               "category": case.get("category", "functional"),
               "requirement": case.get("requirement", "required")}
        row['checks']=expanded_checks(case)
        row['required_checks_by_context']={phase+'/'+variant:
            [c['id'] for c in row['checks'] if c['phase']==phase and c['variant']==variant]
            for phase in row['phases'] for variant in row.get('variants_by_phase',{}).get(phase,row['variants'])}
        if not row.get("purpose") or not row["phases"] or not row["variants"]:
            raise ValueError("case缺少目的、阶段或变体：" + row["id"])
        rows.append(row)
    return rows


def inventory(scope: Path, labs: set[str], wanted: set[str], groups: set[str] | None = None,
              phases: set[str] | None = None, *, tests_root: Path = TESTCASE) -> list[dict]:
    scope = Path(scope).resolve()
    tests_root = Path(tests_root).resolve()
    rows = []
    paths = [tests_root / group["module"] for group in sorted(load(tests_root=tests_root)["groups"], key=lambda g: (g["lab"], g["id"]))]
    available = {path.relative_to(tests_root).parts[0] for path in paths}
    normalized = set()
    for lab in labs:
        matches = {name for name in available if name == lab or str(int(re.match(r"lab(\d+)", name)[1])) == lab}
        if not matches:
            raise ValueError(f"未知或无课程测例的实验：{lab}")
        normalized.update(matches)
    labs = normalized
    registered_rows = [row for path in paths for row in catalog(path, tests_root=tests_root)]
    registered_ids = [row["id"] for row in registered_rows]
    if len(registered_ids) != len(set(registered_ids)):
        raise ValueError("课程模块登记中的测例标识重复")
    rows = [row for row in registered_rows if row["group"].is_relative_to(scope)
            and (not labs or row["group"].relative_to(tests_root).parts[0] in labs)]
    all_ids = [row["id"] for row in rows]
    if len(all_ids) != len(set(all_ids)):
        raise ValueError("课程组登记中的测例标识重复")
    available_labs = {row["group"].relative_to(tests_root).parts[0] for row in rows}
    if labs - available_labs:
        raise ValueError(f"未知或无课程测例的实验：{sorted(labs - available_labs)}")
    # GROUP在LAB范围内匹配完整组路径或唯一短名；CASE再在所得范围解析。
    if groups:
        available_groups = {row["group_name"] for row in rows}
        # GROUP先对当前课程树的完整登记校验，再与LAB范围相交。
        # 演示的默认七组不能让LAB=3误把其他已知组当成拼写错误。
        registered_groups = {g["id"] for g in load(tests_root=tests_root)["groups"] if (tests_root/g["module"]).is_relative_to(scope)}
        selected_groups = set()
        for group in groups:
            matches = {name for name in registered_groups if name == group or name.rsplit("/", 1)[-1] == group}
            if not matches:
                raise ValueError(f"课程完整登记没有公开组：{group}")
            matches &= available_groups
            if len(matches) > 1:
                raise ValueError(f"组名不唯一，请用完整实验/组路径：{group}")
            selected_groups.update(matches)
        rows = [row for row in rows if row["group_name"] in selected_groups]
        all_ids = [row["id"] for row in rows]
    aliases = {}
    for row in rows:
        for alias in (row["display"], row["name"]):
            aliases.setdefault(alias, set()).add(row["id"])
    ambiguous = {value for value in wanted if value not in all_ids and len(aliases.get(value, set())) > 1}
    if ambiguous:
        raise ValueError(f"显示名不唯一，请使用稳定ID：{sorted(ambiguous)}")
    chosen = {value if value in all_ids else next(iter(aliases.get(value, {value}))) for value in wanted}
    if chosen - set(all_ids):
        raise ValueError(f"当前范围没有这些测例：{sorted(chosen - set(all_ids))}")
    if chosen:
        rows = [row for row in rows if row["id"] in chosen]
    # PHASE与GROUP一样：已知名称先对完整登记验证，再与当前用例取交集。
    # 默认main,module不能因为LAB=3或CASE=mq.fifo仅含main而报未知module。
    available_phases = {phase for row in registered_rows for phase in row["phases"]}
    if phases and phases - available_phases:
        raise ValueError(f"课程完整登记没有这些检测阶段：{sorted(phases - available_phases)}")
    rows = phase_rows(rows, phases or set(), strict=False)
    if not rows:
        raise ValueError("当前范围没有已登记的课程测例")
    return rows


def phase_rows(rows: list[dict], phases: set[str], *, strict: bool = True) -> list[dict]:
    """阶段属于同一稳定ID；部分阶段的PASS不能冒充该ID全部登记完成。"""
    if not phases:
        return rows
    available = {phase for row in rows for phase in row["phases"]}
    if strict and phases - available:
        raise ValueError(f"当前范围没有这些检测阶段：{sorted(phases - available)}")
    return [{**row, "phases": [phase for phase in row["phases"] if phase in phases]}
            for row in rows if phases.intersection(row["phases"])]



def modules(*, tests_root: Path = TESTCASE) -> list[dict]:
    """公开组与固定目录约定；编译依赖由build.py表达。"""
    tests_root = Path(tests_root).resolve()
    result = []
    for definition in load(tests_root=tests_root)["groups"]:
        group = tests_root / definition["module"]
        result.append({**definition, "key": definition["id"], "group": group,
                       "artifacts": group / "artifacts",
                       "judge": tests_root / "support/judge/host/stream_judge.py",
                       "cases": catalog(group, tests_root=tests_root)})
    return sorted(result, key=lambda item: (item["lab"], item["key"]))
