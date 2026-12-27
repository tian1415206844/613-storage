#!/usr/bin/env bash
# 在开发包根目录运行。比较检测版、普通版和随包保存的输出。
set -euo pipefail
make -s build/recovery
S=build/sanitize
make -s -j3 BUILD="$S" CXXFLAGS='-std=c++17 -O1 -g -fsanitize=address,undefined -fno-omit-frame-pointer -fno-pie -no-pie -pthread -Wall -Wextra -pedantic' "$S/check" "$S/recovery"
export ASAN_OPTIONS=halt_on_error=1 UBSAN_OPTIONS=halt_on_error=1
"$S/check" >"$S/results.log"
"$S/recovery" >>"$S/results.log"
head -8 docs/开发记录/输出/04_接口.txt >"$S/ref.log"
cat docs/开发记录/输出/03_恢复.txt >>"$S/ref.log"
cmp "$S/results.log" "$S/ref.log"
echo 'ASan + UBSan T01-T08 M01-M11 exit=0 output=equal'
for n in 1 2 3 4 5; do
    build/recovery >"$S/repeat-$n.txt"
    cmp "$S/repeat-$n.txt" docs/开发记录/输出/03_恢复.txt
    echo "repeat=$n M01-M11 exit=0 output=equal"
done
