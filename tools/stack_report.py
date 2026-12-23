#!/usr/bin/env python3
"""Worst-case stack depth of a firmware thread from GCC's call graph.

Reads the -fcallgraph-info=su files (*.ci) of a build directory, resolves
indirect calls (virtual calls of the app) by the method name at the call site,
and prints the deepest call chain from a root function.
"""
import argparse
import collections
import glob
import os
import re
import sys

NODE = re.compile(r'node: \{ title: "([^"]+)" label: "([^"]*)"')
EDGE = re.compile(r'edge: \{ sourcename: "([^"]+)" targetname: "([^"]+)"(?: label: "([^"]*)")?')
BYTES = re.compile(r'\\n(\d+) bytes \(([^)]*)\)')
CALLEE = re.compile(r'([A-Za-z_]\w*)\s*(?:<[^()]*>)?\s*\($')
NAME = re.compile(r'([A-Za-z_]\w*)\(')


def load(build):
    frames, names, edges, indirect = {}, {}, collections.defaultdict(set), collections.defaultdict(list)
    dynamic = {}
    for path in glob.glob(os.path.join(build, '**', '*.ci'), recursive=True):
        with open(path, errors='replace') as f:
            text = f.read()
        for title, label in NODE.findall(text):
            m = BYTES.search(label)
            name = label.split('\\n')[0]
            sym = title.rsplit(':', 1)[-1]
            names.setdefault(sym, name)
            if m:
                frames[sym] = max(frames.get(sym, 0), int(m.group(1)))
                if m.group(2) == 'dynamic':
                    dynamic[sym] = m.group(2)  # alloca / VLA: the size is only a minimum
        for src, dst, label in EDGE.findall(text):
            src = src.rsplit(':', 1)[-1]
            if dst == '__indirect_call':
                indirect[src].append(label)
            else:
                edges[src].add(dst.rsplit(':', 1)[-1])
    return frames, names, edges, indirect, dynamic


_lines = {}


def callee_at(site):
    """The names an indirect call at file:line:col may go through."""
    try:
        path, line, col = site.rsplit(':', 2)
        if path not in _lines:
            with open(path, errors='replace') as f:
                _lines[path] = f.read().split('\n')
        text = _lines[path][int(line) - 1]
    except (OSError, ValueError, IndexError):
        return []
    col = int(col) - 1
    # The column is the call's start (d_.client.fetch(...)) or a '('. At a
    # '(' the call may be the function before it or one in its argument
    # (outer(d_.view.tick(m)) is labelled at the outer '('): both count.
    m = NAME.search(text, col)
    if m and (m.start() == col or ('(' not in text[col:m.start()] and
                                   ';' not in text[col:m.start()])):
        return [m.group(1)]
    names = []
    m = CALLEE.search(text[:col + 1])
    if m:
        names.append(m.group(1))
    if col < len(text) and text[col] == '(':
        names += NAME.findall(text, col + 1)
    return names


def main():
    ap = argparse.ArgumentParser(description=__doc__)
    ap.add_argument('build', help='Zephyr build directory built with -fcallgraph-info=su')
    ap.add_argument('--root', default='main', help='root symbol (default: main)')
    ap.add_argument('--namespace', default='pocket::',
                    help='indirect calls resolve to virtual functions of this namespace')
    ap.add_argument('--budget', type=int, default=0, help='fail if the worst case exceeds it (bytes)')
    ap.add_argument('--max-frame', type=int, default=0,
                    help='fail if one function of the namespace has a larger frame (bytes)')
    ap.add_argument('--exclude', action='append', default=[],
                    help='regex of functions never called on this thread (e.g. the demo client)')
    ap.add_argument('--link', action='append', default=[], metavar='[CALLER:]NAME=SYMBOL',
                    help='an indirect call through NAME (a function pointer member, e.g. '
                         'dispatch_cb), in CALLER only if given, may reach SYMBOL (repeatable)')
    ap.add_argument('--source-root', action='append', default=[],
                    help='C/C++ sources whose indirect calls resolve to the namespace\'s '
                         'virtual methods by name (besides .cpp/.hpp files); repeatable')
    ap.add_argument('--max-unresolved', type=int, default=-1,
                    help='fail if more distinct indirect calls stay unresolved on the '
                         'root\'s paths (-1: no limit)')
    ap.add_argument('--unresolved', type=int, default=12, help='unresolved call names to list')
    ap.add_argument('--top', type=int, default=15, help='largest frames to list')
    args = ap.parse_args()

    frames, names, edges, indirect, dynamic = load(args.build)
    # Virtual methods of the namespace by their unqualified name.
    by_method = collections.defaultdict(set)
    for sym, name in names.items():
        if name.startswith('virtual ') and args.namespace in name:
            m = re.search(r'::(~?\w+)\(', name)
            if m:
                by_method[m.group(1)].add(sym)
    scoped, linked = collections.defaultdict(set), collections.defaultdict(set)
    for link in args.link:
        name, _, sym = link.partition('=')
        if sym not in frames:
            sys.exit(f'--link {link}: {sym} not found in the call graph of {args.build} '
                     f'({len(frames)} functions). If most of a library is missing, the build '
                     'has no .ci files for it (an object restored from ccache has none: '
                     'build with CCACHE_DISABLE=1); otherwise the symbol was renamed or '
                     'inlined: fix the --link.')
        caller, _, name = name.rpartition(':')
        if caller:
            scoped[(caller, name)].add(sym)
        else:
            linked[name].add(sym)
    roots = [os.path.realpath(r) + os.sep for r in args.source_root]

    def virtual_site(site):
        # By name only where a call can be a virtual call of the app: C++
        # (ArduinoJson's allocator calls included) or the app's own headers.
        # A C function pointer (a Zephyr driver API, LVGL) named like an app
        # method stays unresolved.
        path = os.path.realpath(site.rsplit(':', 2)[0])
        return path.endswith(('.cpp', '.cc', '.hpp', '.hh')) or path.startswith(tuple(roots))

    unresolved = collections.defaultdict(set)
    under_roots = 0
    for src, sites in indirect.items():
        for site in sites:
            if not site:
                continue  # no location: a ROM function (memcpy, ...)
            if roots and os.path.realpath(site.rsplit(':', 2)[0]).startswith(tuple(roots)):
                under_roots += 1
            found = set()
            candidates = callee_at(site)
            for target in candidates:
                if (src, target) in scoped:
                    found |= scoped[(src, target)]
                elif target in linked:
                    found |= linked[target]
                elif target in by_method and virtual_site(site):
                    found |= by_method[target]
            if found:
                edges[src] |= found
            else:
                unresolved[src].add(candidates[0] if candidates else site)
    if roots and not under_roots:
        # The .ci files name the sources by the paths of the build: a build
        # from another checkout would leave the app headers' calls unresolved.
        sys.exit(f'no indirect call under --source-root {args.source_root}: '
                 'was the build made from these sources?')

    # After the resolution: an excluded function gets no callees back from it.
    if args.exclude:
        skip = re.compile('|'.join(args.exclude))
        for sym, name in names.items():
            if skip.search(name):
                edges[sym] = set()
                frames[sym] = 0
                names[sym] = name + ' [excluded]'
    if not frames:
        sys.exit(f'no .ci files with stack sizes under {args.build} (-fcallgraph-info=su?)')

    memo, state, cycles = {}, {}, set()

    def depth(sym):
        # Iterative DFS (deep graphs): returns (bytes, chain).
        stack = [(sym, iter(sorted(edges.get(sym, ()))))]
        state[sym] = 1
        best = {sym: (0, None)}
        while stack:
            node, it = stack[-1]
            nxt = next(it, None)
            if nxt is None:
                stack.pop()
                d, child = best[node]
                memo[node] = (frames.get(node, 0) + d, child)
                state[node] = 2
                if stack:
                    parent = stack[-1][0]
                    if memo[node][0] > best[parent][0]:
                        best[parent] = (memo[node][0], node)
                continue
            if state.get(nxt) == 1:
                cycles.add((node, nxt))  # recursion: counted once
                continue
            if state.get(nxt) == 2:
                if memo[nxt][0] > best[node][0]:
                    best[node] = (memo[nxt][0], nxt)
                continue
            state[nxt] = 1
            best[nxt] = (0, None)
            stack.append((nxt, iter(sorted(edges.get(nxt, ())))))
        return memo[sym]

    if args.root not in frames:
        sys.exit(f'root {args.root} not found')
    total, _ = depth(args.root)
    print(f'worst-case stack from {args.root}: {total} bytes')
    node, acc = args.root, 0
    while node is not None:
        acc += frames.get(node, 0)
        print(f'  {frames.get(node, 0):6d} {acc:7d}  {names.get(node, node)[:150]}')
        node = memo[node][1]
    reach, todo = set(), [args.root]
    while todo:
        n = todo.pop()
        if n not in reach:
            reach.add(n)
            todo.extend(edges.get(n, ()))
    names_left = collections.Counter(t for n in reach for t in unresolved.get(n, ()))
    left = sum(names_left.values())
    if names_left:
        print(f'unresolved indirect calls (not counted): {left}: ' +
              ', '.join(f'{t} x{c}' for t, c in names_left.most_common(args.unresolved)))
    if cycles:
        print(f'recursion (counted once): {len(cycles)} back edges, e.g.')
        for a, b in sorted(cycles)[:5]:
            print(f'  {names.get(a, a)[:70]} -> {names.get(b, b)[:70]}')

    own = sorted(((f, s) for s, f in frames.items() if args.namespace in names.get(s, '')), reverse=True)
    print(f'largest frames in {args.namespace}:')
    for f, s in own[:args.top]:
        print(f'  {f:6d}  {names[s][:150]}')

    failed = False
    # "dynamic,bounded" frames are counted with their bound; an unbounded
    # one (alloca, VLA) makes the worst case unknown.
    for n in sorted(n for n in reach if n in dynamic):
        print(f'FAIL: unbounded dynamic frame on the path: {names.get(n, n)[:150]}')
        failed = True
    if 0 <= args.max_unresolved < left:
        print(f'FAIL: {left} unresolved indirect calls > {args.max_unresolved}: '
              'resolve the new ones with --link (or raise the limit)')
        failed = True
    if args.budget and total > args.budget:
        print(f'FAIL: worst case {total} > budget {args.budget}')
        failed = True
    if args.max_frame:
        big = [(f, s) for f, s in own if f > args.max_frame]
        for f, s in big:
            print(f'FAIL: frame {f} > {args.max_frame}: {names[s][:150]}')
        failed = failed or bool(big)
    sys.exit(1 if failed else 0)


if __name__ == '__main__':
    main()
