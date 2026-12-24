#!/bin/sh
# What an id must not do without a word. Each line alone has to be a compile error; the first ones are the check that the frame itself compiles.
set -e
cxx=$1
dir=$(mktemp -d); trap 'rm -rf "$dir"' EXIT
try()
{
	printf '#include "engine.h"\nvoid f(xr_object_id id, xr_graph_id graph, NET_Packet& p, IWriter& w, IReader& r, bool flag) { (void)id; (void)graph; (void)p; (void)w; (void)r; (void)flag; %s }\n' "$1" > "$dir/t.cpp"
	$cxx -std=c++17 -fsyntax-only -I"$here" -I"$root" "$dir/t.cpp" > "$dir/log" 2>&1
}
for good in ';' 'u32 a = id; (void)a;' 'id = 0xffff;' 'id = id == 0xffff ? id : xr_object_id(5);' 'p.w_id(id); w.w_id(graph); r.r_id(graph);' 'if (id == u32(-1) || id < 7u) return;'; do
	try "$good" || { echo "should compile: $good"; cat "$dir/log"; exit 1; }
done
n=0
while IFS= read -r bad; do
	if try "$bad"; then echo "compiles but must not: $bad"; exit 1; fi
	n=$((n + 1))
done <<'L'
u16 a = id;
u16 a = u16(id);
u16 a = (u16)id;
s16 a = id;
u8 a = u8(id);
u16 a = 5; id = a;
xr_object_id b = u16(-1);
if (id == u16(-1)) return;
if (u16(-1) != id) return;
if (id) return;
if (!id) return;
bool b = flag ? true : id;
id = graph;
graph = id;
if (id == graph) return;
p.w_u16(id);
p.r_u16(id);
id = p.r_u16();
p.w(&id, sizeof(id));
p.r(&id, sizeof(id));
w.w_u16(id);
w.w(&id, sizeof(id));
r.r(&id, sizeof(id));
++id;
if (id < 0xffff) return;
if (id >= 65535) return;
L
echo "must_not_compile: ok ($n lines refused)"
