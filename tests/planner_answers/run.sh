#!/bin/sh
# ai_planner_answers: the same plans as before with 0, 1 and 2, fewer questions with 1, and 2 finds an evaluator that
# answers differently when asked twice.
set -e
here=$(cd "$(dirname "$0")" && pwd); root=$here/../..; old=${OLD_COMMIT:-52f48d43}
out=$(mktemp -d); trap 'rm -rf "$out"' EXIT
now() { cat "$root/$1"; }
before() { git -C "$root" show "$old:$1"; }
# "typedef X X;" with X a template parameter: only MSVC takes it. Up to that line the parameter gets another name.
# Also a "typename" where only MSVC does without
own_names() {
	t=$(sed 's/^\(\t*\)\(\(xr_vector<COperatorCondition>\|OPERATOR_VECTOR\|EVALUATORS\)::\(const_\)\?iterator\)/\1typename \2/;s/, COperatorCondition::_value_type(0)/, typename COperatorCondition::_value_type(0)/'); for n in $(printf '%s\n' "$t" | sed -n 's/^\ttypedef \([a-z_]*\) \1;$/\1/p'); do
		t=$(printf '%s\n' "$t" | sed "1,/typedef $n $n;/s/\\b$n\\b/T$n/g;s/typedef T$n T$n;/typedef T$n $n;/"); done
	printf '%s\n' "$t"
}
cut() {
	d=$2; mkdir "$d"; cp "$here"/*.h "$here"/*.cpp "$d"
	for f in operator_condition operator_condition_inline condition_state condition_state_inline operator_abstract operator_abstract_inline; do
		$1 src/xrGame/$f.h | tr -d '\r' | sed '/#include "\(random32\|script_\|stdafx\)/d' | own_names > "$d/$f.h"; done
	$1 src/xrGame/random32.h | tr -d '\r' | sed '/#include/d;s/XRCORE_API//;s/extern .*;//' > "$d/random_part.h"; echo 'CRandom32 Random32;' >> "$d/random_part.h"
	{ $1 src/xrGame/problem_solver.h | tr -d '\r' | own_names | sed '/#.*include/d;/^#pragma once/d'; $1 src/xrGame/problem_solver_inline.h | tr -d '\r'; } |
		sed 's/_operator_ptr _operator)/_operator_ptr the_operator)/;s/m_operator(_operator)/m_operator(the_operator)/;s/(operator_id, _operator)/(operator_id, the_operator)/;s/^\(\t*\)\(\(xr_vector<COperatorCondition>\|OPERATOR_VECTOR\|EVALUATORS\)::\(const_\)\?iterator\)/\1typename \2/' > "$d/solver_part.h"
}
cut now "$out/now"; cut before "$out/before"
# clang: it knows full specializations inside a class
cxx="${CLANG:-clang++} -std=c++17 -O1 -g -w -fms-extensions -fdelayed-template-parsing -fsanitize=address,undefined"
$cxx "$out/now/planner_answers_test.cpp" -o "$out/now/test"; $cxx -DOLD "$out/before/planner_answers_test.cpp" -o "$out/before/test"
"$out/before/test" > "$out/old" 2> "$out/log"; grep questions "$out/log"
for s in 0 1 2; do "$out/now/test" $s > "$out/new" 2> "$out/log"; grep questions "$out/log"; cmp "$out/old" "$out/new"; done
"$out/now/test" 2 3 2>&1 >/dev/null | grep questions | tee "$out/log"; if grep -q ' 0 different' "$out/log"; then exit 1; fi
# mt_npc_act 2: answers asked ahead give the same plans; asked before the world changes, the compare mode finds them changed
for s in 0 1; do "$out/now/test" $s -1 1 > "$out/new" 2> "$out/log"; grep ahead "$out/log"; cmp "$out/old" "$out/new"; if grep -q "ahead 1: 0 answers" "$out/log"; then exit 1; fi; done
"$out/now/test" 1 -1 2 > "$out/new" 2> "$out/log"; grep ahead "$out/log"; cmp "$out/old" "$out/new"; if grep -q " 0 changed" "$out/log"; then exit 1; fi
echo "planner_answers: passed, $(wc -l < "$out/old") plans the same"
