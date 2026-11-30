#!/usr/bin/env bash
# Checks the disassembly of div_latency: every measurement chain must be the
# division immediately followed by `lsr` and `add`, and nothing else in
# between, for each of the three forms (udiv w, sdiv w, udiv x).
#
# A chain is recognised by a division followed by `lsr` of its result; other
# divisions in the binary (the C reference quotient, the shuffle, libc) are
# not followed by that shift and are ignored.
#
# usage: bash scripts/check_chains.sh DISASSEMBLY_FILE   (objdump -d output)

set -euo pipefail
file="${1:?usage: check_chains.sh DISASSEMBLY_FILE}"

awk -F'\t' '
function form(op, operands,   reg) {
    reg = substr(operands, 1, 1)
    return op "_" reg
}
{ line[NR] = $0; mnem[NR] = $2; ops[NR] = $3 }
END {
    bad = 0
    for (i = 1; i <= NR; i++) {
        if (mnem[i] != "udiv" && mnem[i] != "sdiv") continue
        split(ops[i], d, ", ")
        dst = d[1]
        # chain candidate: next instruction shifts the quotient right
        if (mnem[i + 1] != "lsr" || index(ops[i + 1], ", " dst ", #") == 0) continue
        f = form(mnem[i], dst)
        if (mnem[i + 2] != "add") {
            printf "ECHEC chain at %s: obtenu=%s attendu=add after lsr\n", line[i], mnem[i + 2]
            bad++
            continue
        }
        count[f]++
    }
    split("udiv_w sdiv_w udiv_x", need, " ")
    for (k = 1; k <= 3; k++) {
        n = (need[k] in count) ? count[need[k]] : 0
        printf "%s chains: %d\n", need[k], n
        if (n == 0) { printf "ECHEC no %s chain: obtenu=0 attendu>=1\n", need[k]; bad++ }
    }
    exit bad ? 1 : 0
}' "$file"
