# Hull skin tree: where and when it is built

Static analysis of `stormworks64.exe`, PE timestamp `0x6b21ad68` (checked). All addresses are RVAs.
Tools: pefile + capstone, function bounds from `.pdata`, callers from an `e8`/`e9` rel32 scan of `.text`.
Nothing was run, attached or written in the game folder.

"Inferred" marks a conclusion that the listed instructions do not prove by themselves.

## Short answers

| # | Question | Answer |
|---|----------|--------|
| 1 | Builder | `0x4ec370(hydro = body+0x6e0, ring* body+0x398, ring* body+0x3b0, tree* body+0x350, body+0x12c8, body+0x12b0, arg)`. It calls `0x4e9c00` (collect surfaces, seed, first skin face), then `0x4eb0b0` in a loop (edge walk), both of which use `0x4f3910` (flood through open voxels). These three are the only writers of `node+0x98` / `node+0x180`. |
| 2 | When | Once, in the vehicle load task. Single static chain: `c_vehicle_local_thread_task_load` vtable `0xbb4948` slot 1 = `0x5ab820` -> `0x520d00` -> `0x50d090` (per body) -> `0x4ec370`. No other caller exists, so damage, welding or merging do not rebuild it in place; it is rebuilt only when the game runs a new load task for the vehicle. |
| 3 | Storage | Tree header at `body+0x7a8` (= hydro+0xc8): `{u32 size=0x400, u32 half=0x200, node* child[8], u32 leaf_count}`. Nodes are `0x438` bytes, `operator new` `0x9bd998` inside `0x94c5d0`, freed with sized delete `0x9bd58c(p, 0x438)` only in `0x94c8e0`, whose only caller is `0x4e5560` (hydro clear). `0x4e5560` is called from the builder start (`0x4e9c69`) and from the body teardown `0x4fe320` (`0x4fe52c`). |
| 4 | Part list | `body+0x398`: ring of component pointers `{data, cap +0x3a0, head +0x3a4, count +0x3a8}`. Only filter: `0x38bcc0(component)` (rotation must be a signed permutation). No damage or flag test. |
| 5 | Outside test | Two-sided surface set per voxel cell, one seed found by a column scan from the lowest z, then an edge walk over neighbouring surfaces, plus a flood through component voxels with open faces. Inner faces of an unclosed hull are reached (inferred). |
| 6 | Keys | Key = integer voxel position of the face, no offset other than the tree origin (-512,-512,-512). 10 levels, child size 512 down to 1; a leaf is one voxel cell. |
| 7 | Hook | Entry of `0x4ec370`: a 5-byte hook takes 7 bytes, a 14-byte hook takes 15 bytes; both are safe. Details at the end. |

## 1. The builder

### 1.1 Call site (per body)

`0x50d090(body, ?, r8, r9, [rsp+0x28])` is the per-body load step; `rdi = body`.

```
50d0ab: call 0x50b290                 ; first mesh build (known)
50d0cc: call 0x50f220                 ; -> centre of mass, stored at body+0x6c8..0x6d0 (50d0d6..50d0eb)
...
50d297: lea  rax, [rdi + 0x12b0]
50d29e: mov  [rsp + 0x30], rbx        ; 7th arg = r9 of 0x50d090
50d2a3: lea  r8,  [rdi + 0x12c8]
50d2aa: mov  [rsp + 0x28], rax        ; 6th arg = body+0x12b0
50d2af: mov  [rsp + 0x20], r8         ; 5th arg = body+0x12c8
50d2b4: lea  rdx, [rdi + 0x398]       ; 2nd arg = component ring
50d2bb: lea  r8,  [rdi + 0x3b0]       ; 3rd arg = second ring (see 4)
50d2c2: lea  rcx, [rdi + 0x6e0]       ; this = hydro object embedded in the body
50d2c9: lea  r9,  [rdi + 0x350]       ; 4th arg = cell tree
50d2d0: call 0x4ec370
50d2d5: mov  rcx, rbx
50d2d8: call 0x4e37d0
```

`0x4ec370` has exactly one caller (`0x50d2d0`) and no pointer to it in `.rdata`/`.data`.

### 1.2 `0x4ec370` in order

```
4ec3e6: mov byte [rcx + 0x940], 0
4ec3fa..4ec46e: loop over ring hydro+0x848 (room objects): reset each
4ec48c: call 0x4e9c00      ; (hydro, body+0x398, body+0x350, body+0x12c8, body+0x12b0)
4ec491: mov  rcx, r15
4ec494: call 0x4eb0b0      ; one step of the skin edge walk
4ec499: test al, al
4ec49b: je   0x4ec491      ; repeat until it returns 1 (front list empty)
4ec49d: lea  rcx, [r15 + 0xc8]        ; skin tree header
4ec4a4: mov  eax, [rcx + 4] ; neg eax ; origin = -half on all three axes
4ec4b5: lea  rdx, [rcx + 8]           ; root child array
4ec4b9: mov  r9d, [rcx]               ; size
4ec4c1: call 0x94c3c0      ; bounds of every node + aggregation of parents (see 3.3)
4ec4dc: call 0x4ebb70      ; (hydro, body+0x350, &local ring)
4ec4e4..: rooms: seeds from ring body+0x3b0, 0x4f3910 with r9b=0 (4eca97 xor r9d,r9d), 0x4ef2a0, ...
```

So when `0x4ec370` returns the skin tree is complete, including the parent sums. Everything after
`0x4ec4c1` is room building and does not touch `node+0x98`/`+0x180` (the room calls pass `r9b = 0`,
and `0x4f3910` writes the tree only under `cmp byte [rbp+0x118], 0` at `0x4f4746`).

### 1.3 Writers of the 58 slots

Scan of all of `.text` for `[reg + idx*4 + 0x98]` together with `[reg + idx*4 + 0x180]`:

| Function | Write | Called from |
|----------|-------|-------------|
| `0x4e9c00` | `4eafa7 movss [rdi+rax*4+0x98], xmm9` / `4eafb5..4eafc7 [rdi+rcx*4+0x180/0x184/0x188]` | `0x4ec48c` only |
| `0x4eb0b0` | `4ebabb` / `4ebac9..` | `0x4ec494` only |
| `0x4f3910` | `4f4895 movss [r13+rbx*4+0x98], xmm9` / `4f48a3..4f48b7` | `0x4eae66`, `0x4eb94a` (r9b=1), `0x4ecaa4`, `0x4efa63` (rooms, r9b=0) |

`0x8e3b0` also matches the `+0x98` pattern but belongs to an unrelated object (caller `0x91150`); it has no `+0x180` access.

The write, identical in all three (from `0x4f3910`):

```
4f4821: movsxd rbx, [r14 + rdi*4]        ; slot index
4f4832: call   0x354860                  ; area of the slot -> xmm9
4f483b..4f4856: cvtdq2ps of the voxel int3 at [r12], [r12+4], [r12+8]
4f4859..4f486a: mulss by 0.25            ; voxel -> metres
4f4872: call   0x355900                  ; static slot table
4f4882..4f488f: addss [rax + slot*0x30 + 0x20/0x24/0x28]   ; slot centre offset
4f4895: movss  [r13 + rbx*4 + 0x98], xmm9                  ; area (overwrite, not add)
4f489f: lea    rcx, [rbx + rbx*2]
4f48a3: movss  [r13 + rcx*4 + 0x180], xmm6                 ; centre x
4f48ad: movss  [r13 + rcx*4 + 0x184], xmm7
4f48b7: movss  [r13 + rcx*4 + 0x188], xmm8
4f48c8: addss  xmm9, [rcx + 0x798] ; movss [rcx + 0x798], xmm9   ; hydro+0x798 = total skin area
4f48f8: call   0x4e5d20                  ; (hydro, voxel, slot, 0)
```

Centres are in body grid metres (`0.25 * voxel + slot offset`), not relative to the centre of mass.

### 1.4 Slot helpers near `0x354c70`

| Function | Meaning | Evidence |
|----------|---------|----------|
| `0x354860(&slot) -> float` | area of a slot | byte table `0x354960`, 4 classes (below) |
| `0x3549a0(&slot, out int3)` | integer normal of a slot | jump table `0x354bc8`, byte table `0x354c30` |
| `0x354c70(&slot, out float3)` | unit normal (known) | |
| `0x354f60(&slot, out int)` | slot of the back side of the same face | jump table `0x3551c4` |
| `0x355900()` | static table: per slot `0x30` bytes: ring of edges at +8 (`0x38` per edge), centre offset float3 at +0x20; pointer array at +0xae0 indexed by edge id (candidate neighbours) | uses at `4f4882`, `4eb131..4eb152` |
| `0x4e62b0(rot, shape, int3 normal, &slotA, &slotB) -> count` | surface shape + orientation -> 0, 1 or 2 slots | call at `0x4e6025`, `edx = [surface+0x38]` |

Areas (`0x354860`, constants read from `.rdata`): slots 0..5 = 0.0625; slots 6..29 = 0.015625;
slots 30..41 = 0.125 (`xmm7 = sqrt(0.125)^2`, returned at `0x35490b`); slots 42..57 = 0.0883883
(`0.5 * sqrt(0.125) * 0.5`, `0x35491e`). The 0.125 for the 12 diagonals is what the code returns; a
geometric 45 degree face of a 0.25 m cube would be 0.0884.

Integer normals (`0x3549a0`, decoded for all 58): slots 0..5 = +x, -x, +y, -y, +z, -z; slots 6..29
repeat that order (slot mod 6 gives the face, four triangles per face); 30..41 edge diagonals
(30 = (0,1,-1), 31 = (-1,1,0), 32 = (0,1,1), 33 = (1,1,0), 34 = (1,0,-1), 35 = (-1,0,-1), 36 = (0,-1,1),
37 = (1,-1,0), 38 = (0,-1,-1), 39 = (-1,-1,0), 40 = (-1,0,1), 41 = (1,0,1)); 42..57 corners.

Back-side map (`0x354f60`): 0<->1, 2<->3, 4<->5, 6<->7, 8<->9, 10<->23, 11<->22, 12<->25, 13<->24,
14<->27, 15<->26, 16<->17, 18<->19, 20<->21, 28<->29, 30+k<->36+k (k=0..5), 42+k<->50+k (k=0..7).

## 2. Callers and triggers

```
0x4f3910 <- 0x4e9c00, 0x4eb0b0, 0x4ec370, 0x4ef2a0
0x4e9c00 <- 0x4ec48c (0x4ec370)
0x4eb0b0 <- 0x4ec494 (0x4ec370)
0x4ef2a0 <- 0x4ecadb, 0x4ef095 (0x4ec370)
0x4ec370 <- 0x50d2d0 (0x50d090)
0x50d090 <- 0x521294 (0x520d00)
0x520d00 <- 0x5ab8b2 (0x5ab820)
0x5ab820 :  pointer at 0xbb4950 = slot 1 of vtable 0xbb4948, RTTI .?AUc_vehicle_local_thread_task_load@@
```

`0x520d00` loops over every body of the vehicle (ring at `vehicle+0`, count `+0x10`):

```
52125d: cmp  dword [rdi + 0x10], 0
521263..521270: rcx = bodies[(head + ebx) % cap]
521274: mov  r10d, [rdi + 0x178]
52127d: imul rdx, rax, 0xf0 ; add rdx, [rsi]
521287: lea  r9, [rdx + 0x30] ; lea r8, [rdx + 0x18]
521294: call 0x50d090
521299: inc  ebx ; cmp ebx, [rdi + 0x10] ; jb 0x521263
```

The task object is constructed by `0x5aba90` (the only code reference to vtable `0xbb4948`, at `0x5abc82`). Its callers:

| Caller | Situation |
|--------|-----------|
| `0x8cbcbb` in `0x8cbbb0` | drains a request ring at `game+0xce4c8`; request type `0xc` (`8cbc09 mov edx,[rax+8]; sub edx,0xc; je`) creates the load task. Called from `0x8cdaa0` and `0x8d0bf0`, both under `0x8b0b60` <- `update_thread@c_application_state_game` (vtable `0xc09848` slot 1) and `c_application_state_game` slot 6. Which game events post type `0xc` was not traced. |
| `0x63d005` in `0x63c010` | called from `0x63b500` (`0x63bab7`), which runs when a counter at `+0x80` reaches 0 and is reset to `0x3c` (`63ba36..63ba45`). Inferred: periodic vehicle streaming pass. |
| `0x63fa69` in `0x63eaa0` | same parent `0x63b500` (`0x63bb08`, `0x63be0e`). Inferred: same pass, second kind of vehicle. |

Only one vehicle task class exists in RTTI (`c_vehicle_local_thread_task_load`), so there is no
separate "rebuild after damage" task.

Thread: the builder runs inside the task's slot-1 function. Inferred from the class name and from
the known `0x50b290` chain: the load thread, not the game tick. The body is not yet simulated at
that moment (inferred).

What is not rebuilt: there is no call to `0x94c5d0` (insert), `0x94c8e0` (free) or to the three
writers outside this chain, so a destroyed part, a weld, a connector merge or a workbench edit
leaves the existing tree untouched. If the game reacts to such an event by loading the vehicle
again through a new task (not traced), the tree of the new body objects is built by the same chain.

## 3. Storage

### 3.1 The hydro object (`body+0x6e0`)

Constructor `0x4fcff0` (called at `0x4fcd9b` with `lea rcx,[rsi+0x6e0]`), clear `0x4e5560`.

| hydro off | body off | Content | Evidence |
|-----------|----------|---------|----------|
| +0x20 | +0x700 | other octree `{0x400, 0x200, child[8]}`, nodes `0xa0` bytes, read by `0x9a74c0` | `4fd014/4fd01b`, `94cd7b mov edx,0xa0` |
| +0xc8 | +0x7a8 | skin tree header: u32 size `0x400` | `4fd083 mov [rcx+0xc8], 0x400` |
| +0xcc | +0x7ac | u32 half `0x200` | `4fd08d` |
| +0xd0 | +0x7b0 | `node* child[8]` (root level, inline) | `lea r8,[rbx+8]` at `4f47a4` |
| +0x110 | +0x7f0 | u32 number of leaf cells in the tree | `94c77b inc [r14+0x40]` with r14 = header+8; read at `4f0abd` |
| +0x608 | +0xce8 | int3 seed cell, flag byte at +0x614 | `4e5b37..4e5b4a` |
| +0x618 / +0x624 | +0xcf8 / +0xd04 | int3 min / int3 max of all surface cells | `4e5989..4e5a16` |
| +0x630 | +0xd10 | ring of surface cell pointers | `4e5941..4e5982` |
| +0x660 | +0xd40 | surface tree, half `0x200`: cell = `{u64 present, u64 visited, int3 pos}` (0x20 bytes) | `4e5901..4e593c`, `4e5a20 bts` |
| +0x6a8 | +0xd88 | second surface tree (same cell type), filled when `0x4e5800` gets r9b != 0 | `4e5b52..4e5c47` |
| +0x6f0 | +0xdd0 | voxel tree, half `0x200`: cell = u32 mask of open voxel faces | `4e9f97..4ea08d` |
| +0x738 | +0xe18 | ring of edge loops (front of the edge walk) | `4eb0f9..4eb118` |
| +0x798 | +0xe78 | float total skin area | `4f48c8` |
| +0x79c | +0xe7c | float derived from the voxel count | `4ea117` |
| +0x848 | +0xf28 | ring of room objects (`0x140` bytes, ctor `0x4f4c60`) | `4ec890..4ec8f3` |
| +0x860 | +0xf40 | tree voxel -> room index, half `0x100` | `4ec815..4ec82c` |
| +0x908 | +0xfe8 | u32 walk step counter | `4eb0e6 inc` |
| +0x918 | +0xff8 | u32 node depth the drag reader stops at (reset to 8 in clear) | `4e5610`, `4f0686` |

### 3.2 Node (0x438 bytes)

Allocation and init, inside `0x94c5d0` (insert):

```
94c696: mov  ecx, 0x438
94c69b: call 0x9bd998                 ; operator new
94c6ad: mov  [rax + 0x40], ecx(0)     ; count of leaf cells below
94c6b0: mov  eax, [rsp + 0xd0] ; mov [rbx + 0x44], eax   ; depth (0 = child of the header)
94c6ba..94c6dd: qwords +0x48..+0x88 = 0
94c6e4: mov  dword [rbx + 0x90], 0x3f800000
94c6ee..94c708: 0x17d770 on 58 float3 at +0x180
94c70a..94c718: +0x00..+0x3f = 0      ; node* child[8]
94c71c: memset(+0x98, 0, 0xe8)        ; float area[58]
94c738: memset(+0x180, 0, 0xe8)       ; (only the first 0xe8 bytes of the centres)
94c745: mov  [r13], rbx               ; store in the parent child slot
```

| Off | Content |
|-----|---------|
| +0x00 | `node* child[8]` |
| +0x40 | u32 number of leaf cells below (leaf: 1) |
| +0x44 | u32 depth, 0..9 |
| +0x48, +0x60 | double3 min, double3 max (metres) |
| +0x78 | double3 centre of the box |
| +0x90 | float; leaf = 0.125 (`94c4a9`), parents set in `0x35abd0` |
| +0x98 | `float area[58]` |
| +0x180 | `float centre[58][3]` |

Every level uses the same node type; parents hold the summed areas.

### 3.3 Bounds and parent sums: `0x94c3c0` then `0x35abd0`

`0x94c3c0(tree, node* children, int3* origin, size)` recurses over the 8 children with half the
size. For `size == 1` (leaf) it writes min = `0.25*voxel - 0.125`, max = `0.25*voxel + 0.125`,
centre = `0.25*voxel`, `+0x90 = 0.125` (`94c3e0..94c4d2`). For larger nodes it ends with
`94c5bf jmp 0x35abd0`, which rebuilds the node from its children: box = union of the child boxes
(`35ac7c..35ace5`), `area[i] = sum of child area[i]`, `centre[i] = area-weighted mean`
(`35acf0..35ad8b`, divide at `35add0..35ae33`), children with `area[i] <= eps` skipped.

### 3.4 Free

```
4e5560: hydro clear
4e5572: add  rcx, 0x20 ; lea rdx,[rcx+8] ; call 0x94cd20     ; other tree
4e557f: lea  rcx, [rbx + 0xc8]
4e5586: lea  rdx, [rcx + 8]
4e558a: call 0x94c8e0                                        ; skin tree
...
4e5696: mov  [rbx + 0x798], esi(0)

94c8e0: for each of 8 children: if non-null: recurse, then
94c93b: mov edx, 0x438 ; call 0x9bd58c (sized delete) ; mov [rbx], 0
```

`0x94c8e0` callers: `0x4e558a` only. `0x4e5560` callers: `0x4e9c69` (first call in `0x4e9c00`, so
every build starts from an empty tree) and `0x4fe52c` in `0x4fe320`.

`0x4fe320(body, ...)` is the body teardown: it also releases the cell tree (`4fe381 lea rcx,[rbx+0x350]; call 0x935a20`),
the component ring (`4fe38d lea rcx,[rbx+0x398]; call 0x9017b0`) and the ring at `+0x3b0`. Callers:
`0x5228bb` (`0x522870`, reached from `0x5225a0`, `0x5264b0`, `0x522130` <- `0x5ac120` and many `0x83xxxx`/`0x86xxxx`/`0x87xxxx` sites),
`0x524428` (`0x5243c0`), `0x86cf1f`. Thread of these callers: not traced.

### 3.5 Signals for a mod

- "Tree of this body was just built": `0x4ec370` returned; body = `rcx - 0x6e0`. Equivalent: the
  instruction after the call, `0x50d2d5`, where `rdi = body`.
- "Tree of this body is being freed": `0x4e5560` entered with `rcx = body + 0x6e0`. It fires both
  at teardown and at the start of a rebuild, and nothing else frees nodes.
- A cheap validity test between the two: `u32 [body+0x7f0]` (leaf count) is non-zero while a tree exists.

## 4. Part enumeration

`0x4e9c00(hydro, ring* comps = body+0x398, tree* cells = body+0x350, ring* body+0x12c8, ring* body+0x12b0)`:

```
4e9c69: call 0x4e5560                    ; clear
4e9c73: mov  eax, [rbx + 0x10]           ; ring count
4e9c85..4e9c92: rdi = comps.data[(head + i) % cap]
4e9c99: call 0x38bcc0 ; test al,al ; je next          ; skip if the rotation is not valid
4e9ca6: mov  rax, [rdi] ; call [rax + 0x120]          ; override object or 0
4e9cba: lea  rsi, [rax + 0x300]          ; override: buoyancy surface ring
4e9cc3: mov  rsi, [rdi + 0x58] ; add rsi, 0x60        ; default: definition + 0x60
4e9ccd..4e9cf4: for each surface: 0x4e5e90(hydro, component, surface)
4e9cfb: add  r12, 0x318                  ; override: voxel ring
4e9d04: mov  r12, [rdi + 0x58] ; add r12, 0xa8        ; default: definition + 0xa8
4e9d30..4ea0b5: for each voxel (0x3c bytes), for each of 6 faces: if [voxel + 0x38] bit set ->
                rotate, add component voxel, set the bit in the voxel tree hydro+0x6f0
```

- The list is the ring at `body+0x398` (`{data ptr, u32 cap +0x3a0, u32 head +0x3a4, u32 count +0x3a8}`),
  element = component pointer. `0x520d00` writes the body back-pointer into each element:
  `521203 mov rax,[r8+0x398]; mov rcx,[rax+rdx*8]; mov [rcx+0x28], r8`, count read at `521215 [r8+0x3a8]`.
- `0x38bcc0(component)` returns 1 only if the int[9] at `component+0x30` is a signed permutation
  matrix (each row and column has absolute sum 1, `38bcd6..38bd89`). This is the only filter.
- No read of the damage field (`component+8`) and no definition flag or type test in this loop.
  A hook placed after the builder that walks `body+0x398` with the same `0x38bcc0` test sees the same parts.
- Virtual slot `+0x120`: for `c_scene_vehicle_component_block` (vtable `0xc20728`) it is `0x96200`
  (`xor eax,eax; ret`), so blocks use the definition rings. Other component classes can return an
  object with their own surface ring at `+0x300` and voxel ring at `+0x318`. Which classes do so was not traced.
- The ring at `body+0x3b0` (3rd builder argument) is only used for rooms: `4ec500..4ec515` calls
  virtual `+0xc0` on each element to get a component, then requires `[def+0x70] != 0` (buoyancy
  surface count), `[def+0xecc] <= 1 or == 7`, and `0x38bcc0`.

Surface registration, `0x4e5e90(hydro, component, surface)`:

```
4e5ecd..4e5ed9: 0x182db0(component+0x30, surface+0x14)     ; combined rotation
4e5ee6: call 0x35bd00(surface)                             ; surface normal
4e5ffc: mov  edx, [rsi + 0x38]                             ; shape
4e6025: call 0x4e62b0                                      ; -> count in r12d, slots in [rsp+0x40], [rsp+0x44]
4e602a..4e609c: pos = component.voxel(+0x18) + R * surface.voxel(+0)
4e60d3: call 0x4e5800(hydro, pos, slotA, 0, 0)             ; front side
4e6101: call 0x3549a0(slotA)                               ; int normal (slots 0..29; else 0)
4e6132: call 0x354f60(slotA)                               ; back-side slot
4e6162: call 0x4e5800(hydro, pos + normal, backslot, 0, 0) ; back side, in the next cell
4e6167..4e6225: the same for slotB when count >= 2
```

So every buoyancy surface is stored two-sided: slot s in its own cell and the back-side slot in the
neighbouring cell (same cell for slots 30..57). `0x4e5800` sets the bit in the cell's `present`
mask (`4e5a20 bts`), keeps the min/max box, and records the seed cell (5).

## 5. How "outside" is decided

1. Seed cell. `0x4e5800` stores the position of the first registered surface whose slot is one of
   5, 11, 17, 23, 29, 30, 34, 35, 38, 42, 43, 48, 49, 52, 53, 54, 55 (jump table `0x4e5cdc`, byte
   table `0x4e5ce4`; all of them have a normal with a -z part) at `hydro+0x608` (`4e5b33..4e5b4a`).
2. Seed face. `0x4e9c00` walks the column x = `[hydro+0x608]`, y = `[hydro+0x60c]` from z = min z
   to max z (`4eab3d..4eab80`, `4eacf3..4eacfc`). In the first cell that has a surface with one of
   the same 17 slots (table `0x4eb074`/`0x4eb07c`, loop `4eaca0..4eacec`) it takes that face: sets
   its `visited` bit (`4eae42 bts`), builds its edge loop from the slot's edge list and pushes it on
   the front list `hydro+0x738` (`4ead0d..4eae26`), floods (step 4), writes the face (`4eafa7`).
   The lowest downward-facing face of that column is taken as outside by construction.
3. Edge walk, `0x4eb0b0`, one step per call, returns 1 when the front list is empty (`4eb0ec`, `4ebb34`).
   It takes the last edge loop of the front list and its first edge; the static table gives for that
   edge an ordered list of candidates `{int3 offset, edge id, slot}` (`4eb131..4eb152`, entries of
   0x18 bytes). The first candidate whose cell exists and has the slot present wins (`4eb2cd..4eb2dd`).
   If that face is already visited the two edges are cancelled (`4eb301..4eb3e5`); otherwise the face
   is marked visited (`4eb91d bts`), its edges join the loop, it is flooded and written with
   `r9b = 1` (`4eb93a`, `4eb94a`, `4ebabb`). Inferred: the candidate order is "tightest turn first",
   which is what makes the walk stay on the outer skin; the table is filled at run time and was not read.
4. Flood through voxels, `0x4f3910(hydro, int3* cell, slot, bool write, ring* front, obj)`, only for
   slots 0..29 (`4f3954..4f3961`). It starts in the cell in front of the face (`cell + normal`,
   `4f39e0..4f3a18`) and moves only through cells that hold a component voxel whose face mask allows
   it (`4f44d7..4f456c`: lookup in `hydro+0x6f0`, `test [rax], 1 << dir`; expansion `4f4572..4f4b2a`).
   In each cell entered it tests the surfaces that face back against the travel direction (five slots
   per direction, lists at `4f3bc8..4f4450`, test `4f4460..4f447a`); a hit that is not yet visited is
   marked, gets an edge loop on the front list and, with `write`, is written into the tree
   (`4f45b1..4f48f8`). Open air is not flooded: a cell without a voxel ends the branch (`4f44e1`, `4f455a`).
   The voxel mask comes from `[voxel + 0x38]` of the definition voxel (`4e9d49 test [rcx+rax+0x38], ebx`).
   Inferred meaning: "this voxel face is open".
5. Faces never visited by 2 to 4 are left for the room builder (`4ec6c0..`, test of `present` and
   `visited` at `4ec77f..4ec78c`).

Consequence for an unclosed hull (inferred, from the two-sided storage in 4 and the walk in 3): at a
free rim the walk turns onto the back side of the same plate, so the inner faces of an open hull are
part of the skin and get areas. Only faces that the walk cannot reach along edges (inside a closed
shell) stay out. This matches the game giving no sealed room to an open hull.

Each skin face is written once, with the fixed area of its slot; `area[slot]` of a leaf is
overwritten, not accumulated (`4f4895 movss`, no add).

## 6. Octree keys

Header: size `0x400`, half `0x200`, so the root box is voxel `[-512, 511]` on each axis. The key is
the voxel int3 of the face exactly as registered in 4 (`component.voxel + R * surface.voxel`; for
back sides the neighbouring cell). Lookup `0x94c7b0(tree, int3* pos, node* children, int3* origin, size)`:

```
4f4780: add  rbx, 0xc8                 ; header
4f4787: mov  r10d, [rbx + 4] ; neg r10d ; origin = (-half, -half, -half) at [rbp-8..]
4f479a: mov  eax, [rbx] ; mov [rsp + 0x20], eax   ; size
4f47a0: lea  r9, [rbp - 8] ; lea r8, [rbx + 8] ; mov rdx, r13 ; mov rcx, rbx
4f47ae: call 0x94c7b0

94c7c3: test r8, r8 ; je -> return 0
94c7d3: cmp  eax, 1 ; jne ... ; mov rax, r8 ; ret      ; size 1: this node is the leaf
94c7f2: cdq ; sub eax, edx ; sar eax, 1                ; half = size / 2
94c810: lea  r11d, [rbx + rax]                         ; ox + half   (rbx = origin.x)
94c822: lea  edi,  [rsi + rax]                         ; oy + half
94c83e: lea  ebp,  [r14 + rax]                         ; oz + half
94c847: cmp  [r13 + 8], ebp ; cmovge ecx, 8            ; z >= oz+half -> +0x08
94c84e: cmp  [r13 + 4], edi ; cmovge rax, 0x10         ; y >= oy+half -> +0x10
94c867: cmp  [r13], r11d    ; cmovge r8d, 0x20         ; x >= ox+half -> +0x20
94c886: mov  r8, [r8 + rax]                            ; child = children[4*xhi + 2*yhi + zhi]
94c872..94c89e: new origin = (xhi ? ox+half : ox, ...)
94c8a2: call 0x94c7b0                                  ; recurse with size = half
```

Insert `0x94c5d0` uses the same arithmetic (`94c614 shr r15d,1`, `94c630..94c666`), creates a
missing child with depth = its level argument (`94c6b0`) and recurses with depth + 1 (`94c74c..94c776`).
The builder inserts only when the lookup returned 0 (`4f47b9 jne`), with depth 0 (`4f47c7 mov [rsp+0x30], eax` with eax = 0).

| Depth (+0x44) | Node edge in voxels | In metres |
|---|---|---|
| header | 1024 | 256 |
| 0 | 512 | 128 |
| 1 | 256 | 64 |
| 2 | 128 | 32 |
| 3 | 64 | 16 |
| 4 | 32 | 8 |
| 5 | 16 | 4 |
| 6 | 8 | 2 |
| 7 | 4 | 1 |
| 8 | 2 | 0.5 |
| 9 | 1 (leaf, one voxel cell) | 0.25 |

The tree depth is fixed; it does not depend on the body size. What depends on the body size is the
depth at which the drag reader stops, computed each tick in `0x4f0410`:

```
4f05f9: mov  r10d, 0xa ; mov r14d, r10d ; lea r15d, [r10 - 3]     ; 10 and 7
4f05ff..4f063a: xmm2 = largest extent of the box at hydro+0x958..0x980
4f063e: movss xmm1, [8.0]
4f0650: dec r10d ; mulss xmm0, 0.5
4f0658..4f0676: r15d-- while > 2, r14d-- while > 4, repeat while extent > 8.0
4f0686: mov  [rsi + 0x918], r14d
4f0ae4..4f0b21: 0x9a7840(hydro+0xc8, ..., [rsp+0x38] = r15d, [rsp+0x40] = r14d)
```

So a body up to 8 m uses depth 10 (leaves), each doubling of the size lowers it by one, floor 4.
How `0x9a7840` compares these two numbers with `node+0x44` was not traced in full.

## 7. Hook points

### `0x4ec370` (builder entry) - recommended

```
4ec370: 48 8b c4          mov  rax, rsp
4ec373: 48 89 58 10       mov  [rax + 0x10], rbx
4ec377: 4c 89 40 18       mov  [rax + 0x18], r8
4ec37b: 48 89 48 08       mov  [rax + 8], rcx
4ec37f: 55                push rbp
4ec380: 56                push rsi
4ec381: 57                push rdi
4ec382: 41 54             push r12
4ec384: 41 55             push r13
4ec386: 41 56             push r14
```

First 24 bytes: `48 8b c4 48 89 58 10 4c 89 40 18 48 89 48 08 55 56 57 41 54 41 55 41 56`.

- 5-byte hook: overwrites `0x4ec370..0x4ec376` (two whole instructions, 7 bytes). Safe.
- 14-byte hook: overwrites `0x4ec370..0x4ec37e` (four whole instructions, 15 bytes). Safe.
- No rip-relative instruction and no branch in those bytes; no branch in the function targets
  `0x4ec371..0x4ec37f` (checked over the whole function); the only entry is the call at `0x50d2d0`.
- The moved instructions address the home space through `rax = rsp`, so the trampoline must be
  entered with a jump and an unchanged `rsp` (normal for an inline hook).
- In the hook: `rcx = body + 0x6e0`, `rdx = body + 0x398` (component ring), `r9 = body + 0x350`
  (cell tree). Call the original first; on return the tree at `body+0x7a8` is complete with parent sums.
- Stack frame is large (`sub rsp, 0x370` plus 10 xmm saves); no special constraint for a hook.

### Alternatives

`0x50d090` (per-body load step, `rcx = body`), first 24 bytes
`48 89 5c 24 10 48 89 6c 24 18 56 57 41 56 48 83 ec 70 49 8b d9 48 8b f9`:
`mov [rsp+0x10],rbx` (5) `mov [rsp+0x18],rbp` (5) `push rsi` (1) `push rdi` (1) `push r14` (2) `sub rsp,0x70` (4).
5-byte hook = first instruction exactly; 14-byte hook = first five instructions exactly (14 bytes). Safe, single caller `0x521294`.
A post-hook here also has the mesh and the centre of mass ready.

Call site `0x50d2d0` (`e8` rel32, 5 bytes, `rdi = body` before and after): can be redirected instead of an inline hook.

`0x4e5560` (hydro clear, the "tree freed" signal, `rcx = body + 0x6e0`), first 24 bytes
`48 89 5c 24 08 48 89 74 24 10 57 48 83 ec 20 48 8b d9 48 83 c1 20 48 8d`:
`mov [rsp+8],rbx` (5) `mov [rsp+0x10],rsi` (5) `push rdi` (1) `sub rsp,0x20` (4) `mov rbx,rcx` (3).
5-byte hook = first instruction; 14-byte hook = first four instructions (15 bytes). Safe; callers `0x4e9c69`, `0x4fe52c` only.
Note it also runs at the start of every build, before the tree exists.

## Not traced

- Which game events post request type `0xc` (new load task), so whether damage or a merge leads to a fresh load of the vehicle.
- The thread of the teardown callers of `0x4fe320`.
- The run-time contents of the slot/edge table returned by `0x355900` (candidate order of the edge walk).
- Component classes whose virtual `+0x120` returns their own surface and voxel rings.
- Exact use of the two depth numbers inside `0x9a7840`.
