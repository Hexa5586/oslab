"""从唯一公开目录生成课程原生判定表；不引入手写评分副本。"""
from pathlib import Path
import json
from course_catalog import load, expanded_checks


def generate(output: Path) -> Path:
    data = load()
    quote = lambda value: json.dumps(value, ensure_ascii=False)
    lines = ["/* Generated from labs/catalog.toml. */",
             "struct catalog_case {const char *id,*name;};",
             "static const struct catalog_case catalog_cases[]={"]
    lines += ["{" + quote(row["id"]) + "," + quote(row["name"]) + "}," for row in data["cases"]]
    lines += ["};", "struct catalog_check {const char *case_id,*phase,*variant,*id,*label;unsigned measured,textual;uint64_t number;const char *text;};",
              "static const struct catalog_check catalog_checks[]={"]
    for row in data["cases"]:
        for check in expanded_checks(row):
            value = check.get("expected", 0)
            measured = check["kind"] == "measured-equality"
            textual = isinstance(value, str)
            number = 0 if textual else int(value) & ((1 << 64) - 1)
            fields = [quote(row["id"]), quote(check["phase"]), quote(check["variant"]),
                      quote(check["id"]), quote(check["label"]), str(int(measured)),
                      str(int(textual)), str(number) + "ULL", quote(value if textual else "")]
            lines.append("{" + ",".join(fields) + "},")
    lines += ["};", "struct catalog_output {const char *case_id,*phase,*variant,*hex;unsigned index;};",
              "static const struct catalog_output catalog_outputs[]={"]
    for row in data["cases"]:
        for window in row.get("outputs", []):
            lines.append("{"+",".join([quote(row['id']),quote(window['phase']),quote(window['variant']),
                                      quote(window['expected_hex']),str(window['index'])])+"},")
    lines.append("};")
    output.mkdir(parents=True, exist_ok=True)
    path = output / "catalog-data.h"
    path.write_text("\n".join(lines) + "\n")
    return path


def platform_header(output: Path) -> Path:
    values = load()['platform']
    pages = (values['ram_end']-values['free_start'])//values['page_size']
    text = '/* Generated from labs/catalog.toml platform. */\n#ifndef OSLAB_JUDGE_PLATFORM_H\n#define OSLAB_JUDGE_PLATFORM_H\n'
    for name,value in [('RAM_START',values['ram_start']),('RAM_END',values['ram_end']),('POOL_START',values['free_start']),('POOL_PAGES',pages)]:
        text += '#define OSLAB_JUDGE_'+name+' '+str(value)+'ULL\n'
    output.write_text(text+'#endif\n')
    return output
