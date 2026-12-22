#!/usr/bin/env python3
"""Compiler diagnostics + whole-system debug-session suite.

Independent of test/run.sh's shared server: builds/runs throwaway `tt`
compiles and a private `webc serve` so debug stderr can be asserted exactly.

Covers:
  - `.h.tt` compiler errors map to original path:line:col (incl. UTF-8
    byte-column padding and multi-line C islands)
  - `tt --debug[=...]` traces to stderr only; stdout stays a valid header
  - `tr(key, diagnostic)` logs the missing key + seed-file add locations
    once per process and still renders the caller's fallback
  - `webc` global debug flags work before/after the command, `-d<topics>`
    alias, env fallback, and `--no-debug` override
"""
import os
import shutil
import socket
import subprocess
import sys
import tempfile
import time

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
from testlib import Checker, Client  # noqa: E402

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
TT = os.path.join(ROOT, "build", "bin", "tt")
WEBC = os.path.join(ROOT, "build", "bin", "webc")
CC = os.environ.get("CC", "cc")

t = Checker()


def free_port():
    s = socket.socket()
    s.bind(("127.0.0.1", 0))
    port = s.getsockname()[1]
    s.close()
    return port


def clean_env(extra=None):
    env = os.environ.copy()
    for name in ("WEBC_DEBUG", "WEBC_DEBUG_SESSION",
                 "TT_DEBUG", "TT_DEBUG_SESSION"):
        env.pop(name, None)
    if extra:
        env.update(extra)
    return env


def test_template_mapping(tmp):
    tt_path = os.path.join(tmp, "bad.h.tt")
    source = (
        "<div>\n"
        "  <span>ok</span> <c> int good = 1; </c>\n"
        "  <span>\u179f\u17bd\u179f\u17d2\u178f\u17b8</span> "
        "<c> int bad = not_declared_here; </c>\n"
        "  <c>\n"
        "    int multi = also_missing;\n"
        "  </c>\n"
        "</div>\n"
    )
    with open(tt_path, "w", encoding="utf-8") as f:
        f.write(source)
    lines = source.splitlines()
    line3 = lines[2]
    byte_col = len(line3[:line3.index("not_declared_here")].encode()) + 1

    header_path = os.path.join(tmp, "bad.h.tt.h")
    with open(header_path, "wb") as out:
        r = subprocess.run(
            [TT, tt_path], stdout=out, stderr=subprocess.PIPE,
            env=clean_env(), cwd=ROOT,
        )
    t.chk("tt exit 0 on valid template", r.returncode, 0)
    header = open(header_path, encoding="utf-8").read()
    t.chk("tt emits #line mapping", '#line 3 "' + tt_path + '"' in header, True)
    t.chk("tt emits unsigned hex escapes", "\\xffffffe2" in header, False)

    host_path = os.path.join(tmp, "host.c")
    with open(host_path, "w", encoding="utf-8") as f:
        f.write(
            '#include "third_party/nob/nob.h"\n'
            'int main(void) {\n'
            '    String_Builder *sb = 0;\n'
            '    (void)sb;\n'
            f'    #include "{header_path}"\n'
            '    return good;\n'
            '}\n'
        )
    cc = subprocess.run(
        [CC, "-fdiagnostics-column-unit=byte", "-Wall", "-Wextra",
         "-Wswitch-enum", "-I" + ROOT, "-c", host_path,
         "-o", os.path.join(tmp, "host.o")],
        stdout=subprocess.PIPE, stderr=subprocess.PIPE, text=True,
    )
    diag = cc.stderr
    t.chk("bad C island fails compile", cc.returncode != 0, True)
    t.chk("error line 3 byte column maps to .h.tt",
          f"{tt_path}:3:{byte_col}:" in diag, True)
    t.chk("multi-line C island maps to original line 5:17",
          f"{tt_path}:5:17:" in diag, True)
    t.chk("no generated-header diagnostic leaks",
          "bad.h.tt.h:" in diag, False)


def test_tt_debug_flags(tmp):
    tt_path = os.path.join(tmp, "bad.h.tt")
    r = subprocess.run(
        [TT, "--debug=template", tt_path],
        stdout=subprocess.PIPE, stderr=subprocess.PIPE,
        env=clean_env(), cwd=ROOT,
    )
    out = r.stdout.decode("utf-8", "replace")
    err = r.stderr.decode("utf-8", "replace")
    t.chk("tt --debug=template exits 0", r.returncode, 0)
    t.chk("tt debug goes to stderr",
          "tt: debug:" in err and "tt: debug:" not in out, True)
    t.chk("tt stdout is still the generated header",
          out.startswith('#include "src/core/tpl_emit.h"'), True)

    r_env = subprocess.run(
        [TT, tt_path], stdout=subprocess.PIPE, stderr=subprocess.PIPE,
        env=clean_env({"TT_DEBUG": "1"}), cwd=ROOT,
    )
    t.chk("TT_DEBUG enables tt debug", "tt: debug:" in r_env.stderr.decode(), True)

    r_off = subprocess.run(
        [TT, "--no-debug", tt_path], stdout=subprocess.PIPE,
        stderr=subprocess.PIPE, env=clean_env({"TT_DEBUG": "1"}), cwd=ROOT,
    )
    t.chk("tt --no-debug overrides TT_DEBUG",
          "tt: debug:" in r_off.stderr.decode(), False)


def test_webc_debug_and_missing_tr(tmp):
    home = os.path.join(tmp, "home")
    os.makedirs(home, exist_ok=True)
    log_path = os.path.join(tmp, "server.log")
    port = free_port()
    env = clean_env({
        "HOME": home,
        "WEBC_DB": os.path.join(tmp, "diag.db"),
        "WEBC_DEMO": "1",
    })
    with open(log_path, "wb") as log:
        proc = subprocess.Popen(
            [WEBC, "serve", str(port), "--debug=session,http,tr,sql"],
            cwd=ROOT, env=env, stdout=log, stderr=subprocess.STDOUT,
        )
    try:
        c = Client("127.0.0.1", port)
        c.wait_ready()
        st1, body1, _ = c.get("/signup")
        st2, body2, _ = c.get("/signup")
        t.chk("signup still 200 with missing tr keys", (st1, st2), (200, 200))
        html = body1.decode("utf-8", "replace")
        t.chk("missing tr falls back to caller literal",
              "\u1788\u17d2\u1798\u17c4\u17c7" in html, True)
    finally:
        proc.terminate()
        try:
            proc.wait(timeout=5)
        except subprocess.TimeoutExpired:
            proc.kill()
            proc.wait()
    log_text = open(log_path, encoding="utf-8", errors="replace").read()
    lines = log_text.splitlines()

    t.chk("webc --debug after command enables session",
          "DEBUG webc: session command=serve " in log_text, True)
    t.chk("webc debug logs http request",
          "DEBUG webc: http GET /signup" in log_text, True)
    t.chk("webc debug logs http response",
          "DEBUG webc: http response 200 text/html" in log_text, True)
    t.chk("webc debug logs truncated sql",
          "DEBUG webc: sql prepare [sqlite]:" in log_text, True)
    t.chk("webc debug logs i18n resolution",
          "DEBUG webc: i18n active=km" in log_text, True)
    t.chk("sql debug lines are bounded",
          max((len(line) for line in lines), default=0) < 400, True)

    warn_key = "WARN i18n: missing translation key `auth.su_name`"
    t.chk("missing tr warns with key and fallback",
          warn_key in log_text, True)
    t.chk("missing tr warning names seed add locations",
          all(p in log_text for p in (
              "seeds/baseline.sqlite3.sql",
              "seeds/baseline.mysql.sql",
              "seeds/baseline.postgres.sql",
              "migrations/0001_schema.sql",
          )), True)
    t.chk("missing tr warning deduplicated per process",
          sum(1 for line in lines if warn_key in line), 1)

    # Global flag placement + aliases, no server needed.
    for args, want_topics in (
        (["--debug=session", "help"], "topics=session"),
        (["help", "--debug=session"], "topics=session"),
        (["-dsession", "help"], "topics=session"),
        (["--debug-session=session", "help"], "topics=session"),
    ):
        r = subprocess.run(
            [WEBC] + args, cwd=ROOT, env=clean_env(),
            stdout=subprocess.PIPE, stderr=subprocess.PIPE, text=True,
        )
        t.chk(f"webc {' '.join(args[:1])} session log",
              r.returncode == 0 and "DEBUG webc: session " in r.stderr
              and want_topics in r.stderr, True)

    r_env = subprocess.run(
        [WEBC, "help"], cwd=ROOT, env=clean_env({"WEBC_DEBUG": "1"}),
        stdout=subprocess.PIPE, stderr=subprocess.PIPE, text=True,
    )
    t.chk("WEBC_DEBUG env enables session",
          "DEBUG webc: session " in r_env.stderr, True)

    r_off = subprocess.run(
        [WEBC, "--no-debug", "help"], cwd=ROOT,
        env=clean_env({"WEBC_DEBUG": "1",
                       "WEBC_DEBUG_SESSION": "1"}),
        stdout=subprocess.PIPE, stderr=subprocess.PIPE, text=True,
    )
    t.chk("--no-debug overrides debug env",
          "DEBUG webc:" in r_off.stderr, False)


def main():
    tmp = tempfile.mkdtemp(prefix="webc_diag_")
    try:
        test_template_mapping(tmp)
        test_tt_debug_flags(tmp)
        test_webc_debug_and_missing_tr(tmp)
    finally:
        shutil.rmtree(tmp, ignore_errors=True)
    sys.exit(0 if t.summary() else 1)


if __name__ == "__main__":
    main()
