#!/usr/bin/env python3
"""Make a local WHR VU1 input recorder for the terrain regression.

Pass the stock generated vu1_012.cpp as the first argument and a new
translation unit outside the generated source directory as the second.
The recorder is PC-only. Never link it into the distributed executable.
"""
from pathlib import Path
import sys
from whr_terrain import KEY, section

s = Path(sys.argv[1]).read_text()
body = section(s)
if '#include <cstdio>' not in s or body.count('    auto &start = *start_p;') != 1:
    raise ValueError("Unexpected generated source")
instrumented = body.replace('    auto &start = *start_p;', r'''    auto &start = *start_p;
    if (whr_record_calls < 28672 && (whr_record_calls++ % 7u) == 0u) {
        FILE *f=whr_capture_file();
        vu::Entry record = start;
        record.pending = record.code = nullptr;
        if (!f || std::fwrite(&r, sizeof r, 1, f)!=1 ||
            std::fwrite(mem, 16384, 1, f)!=1 ||
            std::fwrite(&record, sizeof record, 1, f)!=1 ||
            std::fwrite(start.code, 16384, 1, f)!=1) std::abort();
        if (whr_record_calls == 28666 && std::fclose(f)!=0) std::abort();
    }''')
out = Path(sys.argv[2])
with out.open('x') as f:
    f.write(s.replace(body,'''static unsigned whr_record_calls = 0;
static FILE *whr_capture_file() {
    static FILE *f=std::fopen("calls.bin","wbx");
    return f;
}
''' + instrumented))
print("Capture",KEY,"using",out)

