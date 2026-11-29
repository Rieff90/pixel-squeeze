# PNG Squeeze

A deterministic lossless PNG encoder for the make.fun `png-squeeze-01-run-20261127` coding bounty.

The encoder reads the contest's stored RGBA8 screenshots, tries lossless palette and channel reductions, compares fixed and adaptive PNG filters, and selects the smallest result from Node's zlib and an original bounded-work DEFLATE parser. Filtering and parsing run in self-contained WebAssembly modules compiled from the included C sources. No package installation, compiler, network access or external executable is needed at runtime.

Run on Node 22.18 or later:

```cmd
node main.ts
```

The sandbox supplies `/input/<id>/image.png`; results are written to `/output/<id>/image.png`. Local directories can be passed as arguments:

```cmd
node main.ts path\to\input path\to\output
```

`MAKEFUN_INPUT_DIR` and `MAKEFUN_OUTPUT_DIR` also support the kit's process driver. These variables select directories only. Filter selection and compression use fixed work counts, ordered iteration, and stable tie breaking; they never consult a clock or random source.

To rebuild the shipped modules, use Zig with its C compiler:

```cmd
node build.mjs path\to\zig.exe
```

The build script asserts that each module has no external imports. The `.wasm` files are runtime artifacts and must be included with the sources. The program accepts the contest's documented input format: non-interlaced RGBA8 with filter 0 on every row. It is not a general-purpose PNG decoder.

Local verification and experiment results live outside this entry in the workspace's preparation directory. Local scores and timings do not establish a final-set rank or reproduce the server's Docker resource limits.

Licensed under MIT; see LICENSE.
