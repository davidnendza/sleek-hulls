# Water drag walk: call path, structs, hook points

Static disassembly of `stormworks64.exe`, PE timestamp `0x6b21ad68` (checked), image base `0x140000000`.
All addresses are RVAs. Nothing was run. "inferred" marks what was not read from an instruction.

Names used below:

- `body` = c_scene_vehicle_body.
- `W` = `body + 0x6e0`, the water/hydro sub-object embedded in the body. Proof: `0x51fde2 lea rcx,[rbx+0x6e0]` is the `this` of the prepare call `0x4efcf0`, in the same call `0x51fde9 lea rdx,[rbx+0x6c8]` (the known centre of mass) and `0x51fe21 mov rax,[rbx+0x6c0]` (the known physics link) are passed as arguments. Also `0x4fc619/0x4fc620`: `rcx=[job+0xb8]; add rcx,0x6e0; call 0x4f0410`.
- `tree` = `W + 0xc8` = `body + 0x7a8`, the surface octree. Root node is embedded at `tree + 8` = `W + 0xd0` = `body + 0x7b0`.

## 1. Call chain

```
0x4fc610  job run (vtable slot at 0xc028d8)        rcx = job
  0x4fc684 call 0x4f0410   body water tick          rcx = W = [job+0xb8]+0x6e0
    0x4f06cf call 0x9a74c0 volume tree walk (buoyancy), tree at W+0x20, root W+0x28
    0x4f0b21 call 0x9a7840 surface tree walk (drag), tree at W+0xc8, root W+0xd0
      0x9a7af7 call 0x9a7840   (recursion, 8 children)
      0x9a797e call 0x4f1ed0   leaf, node deeper than 100 m under the lowest water level
      0x9a7a7e call 0x4f1ed0   leaf, inner node fully under water
      0x9a7b8e call 0x4f1ed0   leaf, node at the stop size, partly or fully under water
        0x4f20fe call 0x4f2190 per-face force (only caller)
      0x9a79a7 / 0x9a7ba1 call 0x4f2cf0   air leaf (same node, same 58 slots)
```

Found by scanning `.text` for `e8/e9 rel32` and `lea reg,[rip+disp]` to each target, and the whole image for 8-byte pointers:
`0x4f1ed0` has exactly the 3 call sites above and no pointer reference. `0x4f2190` has one caller. `0x9a7840` has one outside caller (`0x4f0b21`) plus its recursion. `0x4f1e40` is not a thunk: it is the last unwind chunk of the tick (a matrix copy loop).

A second, separate walker of the same two trees exists: `0x4e4670` calls `0x9a6e60` (volume tree) and `0x9a71b0` (surface tree, leaf routine `0x4e5320`), gated by `0x4e48cb test byte [rcx],4`. Inferred: debug drawing. It does not call `0x4f1ed0`.

### Body tick `0x4f0410`

`rcx = W` (kept in `rsi` for the whole function, `0x4f043b mov rsi,rcx`). Other arguments come from the job: `rdx=[job+0xd0]`, `r8=[job+0xd8]`, `r9=[job+0xc8]`, stack args 5..10 = `[job+0xe0..0x108]` (`0x4fc627..0x4fc67f`). They are not used by the drag walk.

The whole water part is skipped when `byte [W+0x950] == 0` (`0x4f0565`). The surface walk is skipped when `dword [W+0x110] == 0` (`0x4f0abd`; this is root node `+0x40`, the count of voxels in the tree).

Call of the surface walk:

```
004f0ae4 mov [rsp+0x40], r14d        ; arg9 = max level
004f0ae9 lea rcx, [rsi+0xc8]         ; rcx  = tree
004f0af0 mov eax, [rcx]              ;        tree size (1024)
004f0af2 lea rdx, [rsi+0x988]        ;        matrix
004f0af9 mov [rsp+0x38], r15d        ; arg8 = min level
004f0afe lea r9, [rsi+0x7c0]         ; r9   = water surface grid
004f0b05 mov dword [rsp+0x30], 0     ; arg7 = level 0
004f0b0d lea r8, [rcx+8]             ; r8   = root node (W+0xd0)
004f0b11 mov [rsp+0x28], eax         ; arg6 = size
004f0b15 mov [rsp+0x20], rdx         ; arg5 = matrix (W+0x988)
004f0b1a lea rdx, [rbp+0xc0]         ; rdx  = ctx (on the tick's stack)
004f0b21 call 0x9a7840
```

### Walk `0x9a7840`

`walk(rcx=tree, rdx=ctx, r8=node, r9=water grid, arg5=double matrix*, arg6=int size, arg7=int level, arg8=int min_level, arg9=int max_level)`.
`rcx` is only stored and passed on (`0x9a7aee`). Recursion passes `size>>1`, `level+1`, same everything else (`0x9a7ad0..0x9a7af7`).

### Leaf `0x4f1ed0`

`leaf(rcx=ctx, rdx=node, r8=double matrix*, r9=unused, arg5=float frac (by value, on the stack), arg6=float* water_height, arg7=float* surface_normal[3], arg8=float* water_velocity[3])`.

- `r9` is not an argument: two of the three call sites leave it clobbered. The entry spills it (`0x4f1edf mov [rax+0x20],r9`) and the home slot is then reused as the loop index (`0x4f1f76 mov [rsp+0x168],ebx`), whose address goes to `0x354c70`.
- Frame: return address at `rsp+0x148`, so arg5 = `rsp+0x170`, arg6 = `rsp+0x178`, arg7 = `rsp+0x180` (`r13`, `0x4f1f02`), arg8 = `rsp+0x188` (`r12`, `0x4f1ef3`).
- Call sites: fully-submerged fast path passes `frac=1.0`, `&height=0`, normal `(0,1,0)`, velocity `(0,0,0)` (`0x9a7927..0x9a797e`); the other two pass the sampler outputs (`0x9a7a4c..0x9a7a7e`, `0x9a7b64..0x9a7b8e`).

Per slot (loop `ebx = 0..0x39`, `0x4f210d cmp ebx,0x3a`):

```
004f1f60 movss xmm0,[rdi]            ; rdi = node+0x98 + 4*i   (area)
004f1f64 comiss xmm0,[0xc7c2d4]      ; 1e-5
004f1f6b jbe next
004f1f85 call 0x354c70               ; (&i, out float3) -> unit normal of slot i
...      n_world = M3x3 * n           ; M[0],[0x20],[0x40] / [8],[0x28],[0x48] / [0x10],[0x30],[0x50]
004f2047 movss xmm1,[rsi-4]  ; rsi = node+0x188 + 12*i -> centre[i] = node+0x180+12*i
004f204c subss xmm1,[r15+0x88]       ; minus ctx+0x84..0x8c
...      pos = M3x3 * (centre - ctx+0x84)   (rotation only, doubles)
004f1fbd lea r9,[r14+rax*4]          ; rax = i+0x26 -> &node->area[i]
004f20ec lea r8,[rsp+0x60]           ; double pos[3]
004f20f1 mov [rsp+0x20],rax          ; arg5 = leaf arg6 (float* water_height)
004f1fd6 mov [rsp+0x28],r13          ; arg6 = leaf arg7 (surface normal)
004f1fc9 mov [rsp+0x30],&[rsp+0x170] ; arg7 = &frac
004f1faf mov [rsp+0x38],r12          ; arg8 = leaf arg8 (water velocity)
004f20f6 lea rdx,[rsp+0x40]          ; float n_world[3]
004f20fb mov rcx,r15                 ; ctx
004f20fe call 0x4f2190
```

The matrix is column major: columns at `+0`, `+0x20`, `+0x40`, translation at `+0x60` (used by the walk, `0x9a78dd..0x9a78ef`).

## 2. `ctx`

`ctx` is a local of the body tick at `rbp+0xc0` (`0x4f0b1a`), filled at `0x4f07de..0x4f0ada`. It lives only during the tick. Size at least 0xb8.

| ctx off | type | source (instruction) | meaning |
|---|---|---|---|
| +0x00 | ptr | `W+0xab8` (`0x4f07e6`, `0x4f082a`) | force ring (see 5) |
| +0x08 | float3* | `W+0xa88` (`0x4f07fd`, `0x4f0856`) | linear velocity |
| +0x10 | float3* | `W+0xa94` (`0x4f0831`) | angular velocity |
| +0x18 | double[16]* | `W+0xa08` (`0x4f083f`) | matrix copied from `[body+0x6c0]+0x18`; only its translation `+0x60..0x70` is read |
| +0x20,+0x24,+0x28,+0x2c,+0x30,+0x34 | float | constants `+0x60,+0x64,+0x70,+0x68,+0x6c,+0x74` (`0x4f0868..0x4f08c7`) | used by the air leaf |
| +0x38 | float | const `+0xc4` | |
| +0x3c | float | const `+0x94` | |
| +0x40 | float | const `+0x78` | pressure, linear term |
| +0x44 | float | const `+0x7c` | pressure, square term |
| +0x48 | float | const `+0x88` | pressure exponent |
| +0x4c | float | const `+0x80` | suction, linear |
| +0x50 | float | const `+0x84` | suction, square |
| +0x54 | float | const `+0x8c` | suction exponent |
| +0x58 | float | const `+0x90` + clamp((mass-2000)/23000,0,1) * const `+0xd4` (`0x4f0a0c..0x4f0ada`) | friction mass weight |
| +0x5c | float | const `+0xc8` | friction factor |
| +0x60 | float | const `+0x98` | |
| +0x64 | float | (const `+0x98`)^2 | |
| +0x68 | float | const `+0x9c` | |
| +0x6c | float | const `+0xa0` | |
| +0x70 | ptr | `W+0x7b8` (`0x4f09de`) | |
| +0x78 | float3 | copy of `W+0xaa0` (`0x4f07f5`, `0x4f0804`) | copied in prepare from `body+0x1478` |
| +0x84 | float3 | copy of `W+0xaac` (`0x4f080a`, `0x4f0813`) | centre of mass, local; copied in prepare from `body+0x6c8` (`0x4efed6`) |
| +0x90 | float | `W+0x948` (`0x4f0821`) | mass (copied from `[body+0x6c0]+8`, `0x4efd4a`) |
| +0x94 | float | `double W+0x98 - double W+0x80` (`0x4f07de`, `0x4f07ed`) | inferred: z extent of the volume tree root |
| +0x98 | float | `W+0x798` (`0x4f0819`) | total skin area (summed by the tracer, `0x4f48c8`) |
| +0x9c | byte | `|linvel - W+0xaa0|^2 >= ctx+0x64` (`0x4f0a94`) | gates the air leaf (`0x4f2cff`) |
| +0xa0 | ptr | `W+0x8c0` (`0x4f0572`, `0x4f0a46`) | splash ring 1 |
| +0xa8 | ptr | `W+0x8d8` (`0x4f0595`, `0x4f0a4d`) | splash ring 2 |
| +0xb0 | ptr | `W+0x8f0` (`0x4f0a05`, `0x4f0a54`) | splash ring 3 |

"const" = result of getter `0x2f88a0` (a guarded function-static, returns `0xdda8b0`).

### Getting the body from ctx

ctx has no direct body pointer, but six of its fields point into `W`:

```
W    = *(void**)(ctx + 0x00) - 0xab8
body = *(void**)(ctx + 0x00) - 0x1198        (0xab8 + 0x6e0)
```

Cross-checks available in the same call: `*(ctx+0x08) == W+0xa88`, `*(ctx+0x10) == W+0xa94`, `*(ctx+0x18) == W+0xa08`. In the leaf the matrix argument is also inside `W`: `r8 == W+0x988`, so `body = r8 - 0x1068`; the walk passes that pointer down unchanged (`0x9a7938`, `0x9a7a5d`, `0x9a7b68`, `0x9a7af2`). In the tick itself `rsi = W` during the walk.

## 3. Node struct (surface tree), size 0x438

Allocation and init: `0x94c696 mov ecx,0x438; call 0x9bd998` in the insert routine `0x94c5d0`.

| off | type | proof | meaning |
|---|---|---|---|
| +0x00 | node*[8] | `0x94c70d..0x94c718` zeroed; walk `0x9a7ac0..0x9a7b1c` (3 nested loops of 2, `add rbx,8`) | children, index = 4*xbit + 2*ybit + 1*zbit (`0x94c62b..0x94c666`: x adds 0x20, y adds 0x10, z adds 8) |
| +0x40 | int | `0x94c6ad`, `0x94c77b inc [r14+0x40]`, `0x94c781` | number of voxels inserted below this node |
| +0x44 | int | `0x94c6b7` | level of the parent the node was created under (root child = 0) |
| +0x48 | double[3] | `0x94c41c..0x94c438`, `0x35ac7c..0x35acb5` | AABB min, body-local metres |
| +0x60 | double[3] | `0x94c466..0x94c482`, `0x35acba..0x35ace5` | AABB max |
| +0x78 | double[3] | `0x35ae77..0x35ae87`, `0x94c4ba..0x94c4ca`; walk `0x9a7861..0x9a7876` | centre = (min+max)/2 |
| +0x90 | float | `0x35aeeb`, `0x94c4a9`; walk `0x9a7906` | radius = half the AABB diagonal; fixed 0.125 for a one-voxel node |
| +0x94 | - | | padding |
| +0x98 | float[58] | leaf `0x4f1efb`, tracer `0x4f4895` | area per slot, m2 |
| +0x180 | float[58][3] | leaf `0x4f1f0a`, tracer `0x4f48a3..0x4f48b7` | centre per slot, body-local metres |
| 0x438 | | 0x180 + 58*12 | end |

There is no voxel key and no leaf flag in the node. The position is implied by the path; the walk knows a node is a voxel only from `size == 1`.

Tree header at `W+0xc8`: `+0` int size = 0x400, `+4` int offset = 0x200 (constructor `0x4fd083`, `0x4fd08d`), `+8` root node embedded. The root covers voxel coordinates `-512 .. 511` on each axis: origin passed as `-offset` three times (`0x4f4787..0x4f4796`, `0x4ec4a4..0x4ec4b1`). One voxel = 0.25 m (`0x94c3e0`, `0x4f4859`). Child choice: `coord >= origin + size/2` sets the bit; the child's origin is `origin` or `origin + size/2` (`0x94c630..0x94c685`).

How the data gets there:

- Tracer `0x4f3910`, per outer face of a voxel: find the size-1 node with `0x94c7b0(tree, int3* voxel, root, int3* origin, size)`, create the path with `0x94c5d0(tree, int3* voxel, xmm2=0, root, int3* origin, size, level 0)` if missing, then `area[slot] = 0x354860(&slot)` and `centre[slot] = voxel*0.25 + table[slot].offset` (`0x4f4821..0x4f48b7`). The area is assigned, not added.
- Finalize `0x94c3c0(tree, node, int3* origin, size)`, called once from the builder `0x4ec370` at `0x4ec4c1`: voxel nodes get AABB = `voxel*0.25 +/- 0.125`, centre, radius 0.125; inner nodes recurse and then tail-jump to `0x35abd0`, which sets AABB = union of children, `area[i] = sum of child area[i]` (children with area > 1e-7), `centre[i] = area-weighted mean of child centres`, node centre and radius.

So every inner node carries the summed 58 areas and mean centres of everything below it. That is what the leaf routine reads when the walk stops above voxel size.

Slot normals (`0x354c70`, read out of its jump table): slots 0..29 are five repeats of `+x, -x, +y, -y, +z, -z` (slot % 6); 30..41 the twelve 45 degree edges `(0,.707,-.707) (-.707,.707,0) (0,.707,.707) (.707,.707,0) (.707,0,-.707) (-.707,0,-.707) (0,-.707,.707) (.707,-.707,0) (0,-.707,-.707) (-.707,-.707,0) (-.707,0,.707) (.707,0,.707)`; 42..45 `(+,+,-) (-,+,-) (-,+,+) (+,+,+)` * 0.577; 46..49 `(-,-,+) (+,-,+) (+,-,-) (-,-,-)` * 0.577; 50..53 repeat 46..49; 54..57 repeat 42..45.

### Wet test and stop size

In `0x9a7840`, with `c = M * node.centre` (world, doubles), `y = c.y`, `r = node.radius`, grid `g = W+0x7c0`:

1. `0x9a78f4 cmp level,min_level; jb` to step 3 when `level < min_level`.
2. `level >= min_level`:
   - `0x9a78fd..0x9a7925`: if `g+0x28 - 100.0 > y + r` -> leaf with frac 1, flat water, return. (`g+0x28`/`g+0x2c` are both set to the water level when the grid is flat, `0x4eff5a`; inferred: otherwise lowest and highest sampled height.)
   - `0x9a7988..0x9a799c`: else if `y - r > g+0x2c` -> air leaf `0x4f2cf0(ctx, node, matrix)`, return.
3. `0x9a7a09`: `h = sample(g, &c, &height, normal, velocity)` (`0x35a6e0`).
4. `0x9a7a0e..0x9a7a21`: if `size <= 1` or `level >= max_level` -> stop case (6).
5. Otherwise, if `level >= min_level`: `h > y + r` -> leaf with frac 1 (`0x9a7a2c..0x9a7a7e`); `y - r > h` -> air leaf (`0x9a7a88..0x9a7a93`); else recurse. If `level < min_level`: always recurse (`0x9a7a27 jb 0x9a7a99`).
6. Stop case `0x9a7b28`: `frac = (h - y + r) / (2r)`; if `frac > 0`: clamp to 1 and call the leaf with it; if `frac < 1` (or `<= 0`) also call the air leaf (`0x9a7b93..0x9a7ba1`).

So: nodes above `min_level` are never taken whole; from `min_level` on a node is taken whole as soon as it is fully under the sampled surface; at `max_level` (or voxel size) a partly wet node is taken with its whole area and `frac` between 0 and 1. `frac` does not scale the force (see 5).

Levels, in the tick (`0x4f05f9..0x4f0679`):

```
r10 = 10 (volume tree max), r14 = 10 (surface max), r15 = 7 (surface min)
extent = max over x,y,z of (W+0x970.. - W+0x958..)        ; body AABB, copied from body+0x500
while extent > 8.0:  extent *= 0.5; r10--; r15 = (r15 <= 2 ? r15 : r15-1); r14 = (r14 <= 4 ? r14 : r14-1)
[W+0x918] = r14
```

This confirms the earlier re-creation and adds two floors: the minimum level never goes below 2 and the maximum never below 4. Level 10 = size 1 = one voxel (0.25 m); max level 9 stops at 0.5 m nodes, 8 at 1 m, and so on. Extent up to 8 m: 10/7; up to 16 m: 9/6; up to 32 m: 8/5; up to 64 m: 7/4.

## 4. Where the tree root is

`tree = body + 0x7a8` (`W + 0xc8`): `int size` (1024) at `+0`, `int offset` (512) at `+4`, root node embedded at `body + 0x7b0`. Proofs: tick `0x4f0ae9..0x4f0b0d`, builder `0x4ec49d..0x4ec4c1`, tracer `0x4f4780..0x4f47ae`. Root `+0x40` (`body+0x7f0`) is the voxel count; 0 means no skin.

To walk every node: start at `body+0x7b0`, size 1024, origin `(-512,-512,-512)`; child `k` (0..7) at `node+8k`, child origin adds `size/2` on x when `k&4`, y when `k&2`, z when `k&1`; a node with `size == 1` is one voxel at that origin.

The tree is rebuilt by `0x4ec370(W, ...)` (callers `0x50d2d0`, with `0x50d2c2 lea ..,[reg+0x6e0]`). A side table keyed by node pointers must be refreshed after that.

## 5. Per-face force `0x4f2190`

`face(rcx=ctx, rdx=float n[3] (world, unit), r8=double pos[3] (relative to the centre of mass, world axes), r9=float* area, arg5=float* water_height, arg6=float* surface_normal[3], arg7=float* frac, arg8=float* water_velocity[3])`.
Frame: return address at `rsp+0x168`; arg5 `rsp+0x190` (`r12`), arg6 `rsp+0x198` (`r14`), arg7 `rsp+0x1a0` (`r15`), arg8 `rsp+0x1a8` (`0x4f2382..0x4f2398`, `0x4f22e3`).

What it does:

- `v = *ctx[+8] + (*ctx[+0x10]) x pos` (`0x4f2227..0x4f22ba`), minus `water_velocity * const[+0xd8]` (y also times `const[+0xdc]` when negative) (`0x4f22d6..0x4f233e`). `s = |v|`.
- If `0 < *frac < 1`: appends a 0x38-byte record to the ring at `ctx+0xa0` (`0x4f23a8..0x4f24b8`).
- If `s > 0`: `c = dot(v/s, n)`.
  - Friction: `-v/s * const[+0xe0] * ctx[+0x5c] * (20/(s*ctx[+0x94]*1e6+10)+1.5)*0.00075 * area * ctx[+0x58] * s^2` (`0x4f24c7..0x4f25a3`).
  - `c > 0`: `-n * (s*ctx[+0x40] + s^2*ctx[+0x44]) * area * pow(c, ctx[+0x48])` (`0x4f25d0..0x4f262e`). With `0 < *frac < 1` an extra slam term along `surface_normal` and possibly a record in the ring at `ctx+0xb0` (`0x4f2639..0x4f28d5`).
  - `c <= 0`: `+n * (s*ctx[+0x4c] + s^2*ctx[+0x50]) * area * pow(-c, ctx[+0x54])` (`0x4f2926..0x4f298c`). With `0 < *frac < 1` and `dot(v,n) < -5`, a record in the ring at `ctx+0xa8` (`0x4f29a5..0x4f2b0f`).
- Cap, per call: `0x4f2bff mulss xmm7,[rbx+0x90]; mulss xmm7,0.5; divss xmm7,60.0; comiss xmm0,xmm7` -> if `|F| > s*mass/120` the sum is scaled down (`0x4f2c19..0x4f2c26`).
- Output: if the sum is not exactly zero, one 0x30-byte entry `{double pos[3], double F[3]}` is appended to the ring at `*(ctx+0)` = `W+0xab8` (`0x4f2c2b..0x4f2cac`; grow `0x948a00`, capacity doubles, minimum 0x20). Ring header: `+0` data, `+8` capacity, `+0xc` head, `+0x10` count.

Nothing else is written. It does not touch the node and does not get the slot index: from the node it receives only `&area[i]`, read once (`0x4f254b movss xmm0,[r13]`).

Where the entries go: `0x4effd0(W, ...)` (called from `0x5ad80d`) sums them into force `W+0x928` and torque `W+0x934 = sum(pos x F)` (`0x4f0160..0x4f028c`) and queues two commands for the physics object `[W+0x910]`. The ring is emptied in the prepare call `0x4efcf0` (`0x4efef0..0x4eff13`); the three splash rings at the start of the tick (`0x4f0572..0x4f05ee`).

Calling it more often than 58 times per node, with any unit normal and positive area: safe as far as the code shows. There is no per-node or per-slot counter or fixed buffer; each call adds at most one force entry and, only when `0 < *frac < 1`, at most two splash records. Points to keep in mind:

- The cap is per call, so splitting one face into several calls raises the total cap; merging lowers it.
- `n` must be unit length (`c` goes into `pow`).
- Pass `frac`, `water_height`, `surface_normal`, `water_velocity` through from the leaf's own arguments. With `*frac == 1` no splash record is written.
- `pos` must be built like the leaf does: `M3x3 * (local_point - ctx[+0x84])`.

Global and thread state: reads the constants singleton through `0x2f88a0` (static-init guard through the TLS slot `gs:[0x58]`, read-only afterwards); heap allocation when a ring grows; everything else is in `ctx`, the stack and rings owned by this body's `W`. No other global or thread-local was seen. Two threads must not run it for the same body at once.

## 6. Entry bytes and hook safety

| function | first 24 bytes | instruction ends | 5-byte hook | 14-byte hook |
|---|---|---|---|---|
| `0x4f1ed0` leaf | `48 8b c4 48 89 58 08 48 89 68 10 48 89 70 18 4c 89 48 20 57 41 54 41 55` | 3, 7, 11, 15, 19, 20, 22, 24 | safe, copy 7 | safe, copy 15 |
| `0x4f2190` face | `48 8b c4 53 56 41 57 48 81 ec 50 01 00 00 f2 41 0f 10 68 08 49 8b f0 f2` | 3, 4, 5, 7, 14, 20, 23 | safe, copy 5 | safe, copy 14 |
| `0x4f0410` tick | `4c 8b dc 55 56 49 8d ab 88 fd ff ff 48 81 ec 68 03 00 00 48 8b 05 e6 bb` | 3, 4, 5, 12, 19, then a rip-relative `mov rax,[rip+..]` (cookie) at 19 | safe, copy 5 | safe, copy 19 (stop before offset 19) |
| `0x9a7840` walk | `48 89 4c 24 08 55 56 57 41 55 41 56 41 57 48 8d 6c 24 f9 48 81 ec b8 00` | 5, 6, 7, 8, 10, 12, 14, 19 | safe, copy 5 | safe, copy 14 |

No rip-relative instruction and no jump target lies inside the copied bytes of any of them (the only branches back into these functions go to loop heads far past the prologue). `0x4f1ed0`, `0x4f2190` and `0x4f0410` start with `mov rax,rsp` / `mov r11,rsp` and use that register for the saves, so the trampoline must jump, not call, into the copied bytes.

Best single detour: the leaf `0x4f1ed0`. It is the only per-node work for drag, has three direct callers and no pointer use, gets `ctx`, the node, the matrix and all water data, and the body follows from `ctx` (`*(ctx) - 0x1198`). A replacement loops over its own faces and calls the original `0x4f2190`, or falls through to the original leaf for nodes it does not handle. The alternative is to replace the whole walk by patching the single call at `0x4f0b21` (`e8 1a 6d 4b 00`) or detouring `0x9a7840`; note the detour then also sees every recursive call.

The air leaf `0x4f2cf0(ctx, node, matrix)` reads the same `area[58]`/`centre[58]` for the dry part of a node (entry `48 8b c4 55 41 56 41 57 48 81 ec 00 01 00 00 80 b9 9c 00 00 00 00 4d 8b`). A mod that changes only the wet faces leaves air drag on the game's faces.
