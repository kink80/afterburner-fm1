#!/bin/sh
# The library's stack use per level of each recursion, summed from -fstack-usage files (make stack).
# Usage: tools/stack_levels.sh <dir of .su files> <SP_MAX_NEST> <SP_MAX_PARSE_DEPTH> <SP_MAX_MINI_DEPTH>
#
# Each chain below is the cycle of calls one nesting level makes, from the code: a function
# missing from the .su files was inlined into its caller by this compiler and counts 0 (it
# is printed as such). With another compiler (JieLi PI32v2 clang), check the chains still
# hold: an inlined function is fine, a new out-of-line helper on the path is not counted.
# README.md, Stack, quotes this output.
set -eu
dir=$1 nest=$2 parse=$3 mini=$4
cat "$dir"/*.su | awk -F'\t' -v nest="$nest" -v parse="$parse" -v mini="$mini" '
{   # "src/pattern.c:857:query<TAB>144<TAB>static" -> size["pattern.c:query"] = 144
    split($1, a, ":"); f = a[1]; sub(/.*\//, "", f); size[f ":" a[3]] = $2
}
function chain(name, fns,    n, i, t, s, out) {
    n = split(fns, fn, " "); t = 0; out = ""
    for (i = 1; i <= n; i++) {
        s = (fn[i] in size) ? size[fn[i]] : 0
        t += s
        out = out (i > 1 ? " + " : "") fn[i] "(" ((fn[i] in size) ? s : "inlined") ")"
    }
    printf "  %-44s %5d  = %s\n", name, t, out
    return t
}
END {
    print "query nesting (sp_query), bytes per level of query(), one per pattern node on the path:"
    args = "pattern.c:with_args pattern.c:join_level pattern.c:join_level "
    q = chain("euclid, three patterned arguments", "pattern.c:query " args "pattern.c:join_level pattern.c:apply_euclid signal.c:apply_structure")
    rib = chain("ribbon, patterned arguments", "pattern.c:query " args "pattern.c:apply_window pattern.c:q_early")
    chain("beat, patterned arguments", "pattern.c:query " args "pattern.c:apply_window")
    if (rib > q) q = rib
    echo = chain("echo, three patterned arguments", "pattern.c:query " args "pattern.c:join_level pattern.c:apply_echo pattern.c:q_early")
    zoom = chain("zoom, patterned arguments", "pattern.c:query " args "pattern.c:apply_zoom pattern.c:cycle_window")
    bite = chain("bite", "pattern.c:query pattern.c:q_bite pattern.c:cycle_window")
    if (echo > q) q = echo
    if (zoom > q) q = zoom
    if (bite > q) q = bite
    chain("ply/press, patterned argument", "pattern.c:query pattern.c:with_arg pattern.c:join_arg pattern.c:apply_ply")
    chain("plyWith, squeeze", "pattern.c:query structure.c:query_structure structure.c:q_bind")
    chain("iter, patterned argument", "pattern.c:query structure.c:query_structure pattern.c:with_arg pattern.c:join_arg structure.c:apply_iter pattern.c:q_early")
    chain("every, patterned argument", "pattern.c:query structure.c:query_structure pattern.c:with_arg pattern.c:join_arg structure.c:apply_every")
    chain("degradeBy, patterned argument", "pattern.c:query signal.c:query_signal pattern.c:with_arg pattern.c:join_arg signal.c:apply_degrade")
    chain("scale/transpose, patterned argument", "pattern.c:query tonal.c:query_tonal pattern.c:with_arg pattern.c:join_arg tonal.c:apply_tonal")
    range = chain("range, patterned arguments", "pattern.c:query signal.c:query_signal " args "signal.c:apply_range")
    if (range > q) q = range
    chain("mini a .. b", "pattern.c:query pattern.c:q_rangeseq")
    chain("add/sub/...", "pattern.c:query tonal.c:query_tonal tonal.c:q_op")
    chain("fastcat", "pattern.c:query pattern.c:q_fast pattern.c:q_slowcat pattern.c:q_early")
    chain("fast/slow, plain argument", "pattern.c:query pattern.c:with_arg pattern.c:q_apply pattern.c:q_fast")
    chain("stack", "pattern.c:query")
    b = chain("base: sp_query", "sp.c:sp_query")
    printf "  at the limit, worst: %d x %d + %d = %d\n\n", nest, q, b, nest * q + b
    print "code nesting (sp_compile), bytes per level of SP_MAX_PARSE_DEPTH:"
    p = chain("a call in an argument", "parse.c:parse_unary parse.c:call parse.c:parse_expr parse.c:parse_term")
    chain("a function as an argument (2 levels)", "parse.c:parse_unary parse.c:call parse.c:parse_function parse.c:function_body parse.c:parse_expr parse.c:parse_term")
    chain("unary minus", "parse.c:parse_unary")
    print "mini-notation nesting, bytes per level of SP_MAX_MINI_DEPTH:"
    m = chain("brackets", "mini.c:slice mini.c:stack_or_choose mini.c:sequence mini.c:element")
    chain("euclid arguments a(b(c, d), e)", "mini.c:element mini.c:euclid_args mini.c:euclid_args3")
    cb = chain("base: sp_compile, js_parse", "sp.c:sp_compile parse.c:js_parse")
    mb = chain("base: mini_parse (from a call)", "mini.c:mini_parse")
    printf "  at the limits, worst: %d x %d + %d x %d + %d + %d = %d\n\n", parse, p, mini, m, cb, mb, parse * p + mini * m + cb + mb
    print "compile-time walks of the tree, bytes per level of SP_MAX_NEST (they do not overlap):"
    w = chain("lambda substitution", "structure.c:subst")
    chain("n()/note() renaming", "funcs.c:map_node")
    chain("sharing scan", "funcs.c:sh_scan")
    chain("played fields", "funcs.c:pf_node")
    chain("nesting check (sp_compile)", "structure.c:nest_height")
    chain("clearing the marks", "structure.c:node_unmark")
    printf "  at the limit, worst: %d x %d = %d (on top of the parser stack at that point)\n", nest, w, nest * w
}'
