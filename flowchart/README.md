# cake-adapt current-code flowcharts

[Rendered viewer](https://raw.githack.com/huydoan94/cake-adapt/main/flowchart/index.html)
(or `index.html` locally): 16 linked diagrams, no build step. The hosted link
reads the branch in its URL; a workflow (`tools/githack-links.py`) rewrites it
to each pushed branch.

| File | Role |
| --- | --- |
| `flowchart-data.json` | graph data; the only file edited by hand |
| `generate.mjs` | generator |
| `diagrams/*.dot`, `diagrams/*.svg` | Graphviz sources, vector images |
| `source-manifest.json` | source commit, package version, Graphviz version, SHA-256 of every referenced source (a changed hash = chart may be stale) |

## Regenerating

| Rule | Detail |
| --- | --- |
| Agents | same generator and rules for Claude and Codex ([COLLABORATION.md](../COLLABORATION.md)) |
| Renderer | check `HANDOFF.md` for the approved one before fetching; installs and npm downloads need approval; tools and npm cache in ignored `build/`; nothing system-wide, no SDK target changes |
| When | after source changes; policy-only edits need no regeneration |
| References | `path:function`, resolved to the function's line; a missing function fails the run, so stale references surface |

Edit `flowchart-data.json`, then (Node.js 18+):

```sh
node flowchart/generate.mjs
```

It uses Graphviz `dot`, or the WebAssembly build via `GRAPHVIZ_MODULE`. The
approved local renderer (`@hpcc-js/wasm-graphviz` 1.29.2, Graphviz 16.1.0,
which rendered the committed diagrams; npm cache `build/graphviz-npm-cache/`):

```sh
GRAPHVIZ_MODULE="$PWD/build/graphviz-renderer/node_modules/@hpcc-js/wasm-graphviz/dist/index.js" \
    node flowchart/generate.mjs
```
