# Part geometry in game memory: surfaces, mirroring, slopes, hull faces, damage

Static reverse engineering of `stormworks64.exe`, PE timestamp 0x6b21ad68 (checked), image base 0x140000000.
All addresses are RVAs. Nothing was run or attached; the game folder was only read.

How to read the evidence marks:

- **[asm]** the fact is read straight from the instructions listed or cited.
- **[emu]** the fact comes from running the game's own function offline, in a small Python x86-64 emulator over the
  mapped image (no game process). The function address is given. Results are exact for the inputs tried.
- **[inferred]** a conclusion that no single instruction proves.

Units: one voxel = 0.25 m. A voxel with integer coordinate `c` has its centre at `0.25*c` m and spans +-0.125 m.

## 0. Short answers

1. The vertex ring at surface+0x58 holds 28-byte vertices `{float3 pos, u32 colour, float3 normal}` in metres, in the
   part (definition) frame, relative to the centre of the part's anchor voxel, with the surface's own voxel offset
   already added. Indices at +0x40 are u16 triangle lists, clockwise seen from outside. Both are filled once per
   definition variant by 0x35cf30 -> 0x332040, for visual surfaces and for buoyancy surfaces (buoyancy ones are
   double sided). Body position = `rot * v + 0.25 * component_voxel`, nothing else.
2. A definition is 8 objects, one per flip mask 0..7 (bit0 = X, bit1 = Y, bit2 = Z). Each object starts with the same
   table of 8 pointers, indexed by mask. Each has its own mask in the byte at +0x40 and its own, already mirrored,
   surfaces and meshes. `component+0x58` points at the variant in use, so `*(u8*)(def+0x40)` is the flip mask, and no
   extra mirror step is needed when reading the vertices.
3. Yes. Shapes 9..66 are real polygons from a table at RVA 0xdc8170 (0x70 bytes per shape, filled at start-up by
   0x83ef0). The vertices in ring +0x58 are the true corners of the sloped and partial faces. The full table is in
   section 3.
4. Slots 0-5 are full faces, 6-29 quarter faces (4 per face), 30-41 the 12 diagonal wedge planes, 42-49 and 50-57 the
   8 corner planes (pyramid and inverse pyramid). Shape 1 sets one full face slot, shape 2 two quarter slots, shape 6
   one diagonal slot plus its opposite, shape 7 a 42-49 slot plus slot+8, shape 8 a 50-57 slot plus slot-8. Only 1x1
   parts have shapes 6/7/8 among their buoyancy surfaces; the long parts list flat faces only (shape 1 and 2).
5. There is no "destroyed" flag. The only per-part state is the damage counter at component+8, capped at 50 by
   0x38bfd0. The mesh builder never reads it. For hull purposes the game works per hull cell and by position: a hit
   opens the face slots of the hull cell at the hit point (0x504030), and parts of type 0 near a hit with damage > 0
   are put on a list (0x50505a). A part at damage 50 is still fully present.

## 1. Surfaces and their meshes

### 1.1 Surface struct (0x130 bytes)

Allocated with `mov ecx, 0x130` at 0x9667c2; read from XML by 0x35baf0. **[asm]**

| offset | type | meaning | proof |
|---|---|---|---|
| +0x00 | int[3] | voxel ("position" in the XML), part frame | 0x35cf4f.. converts it with 0.25 |
| +0x0c | u32 | orientation 0..5 | 0x35bc06 |
| +0x10 | u32 | rotation 0..3 | 0x35bc1c |
| +0x14 | int[9] | turn matrix = 0x35d080(orientation, rotation), by columns | 0x35bc52-0x35bc5c |
| +0x38 | u32 | shape | reader 0x9a12c0 |
| +0x3c | u32 | trans_type | reader 0x9a1500 |
| +0x40 | ring | mesh A indices, u16 (count at +0x50) | 0x50acba-0x50acd3 |
| +0x58 | ring | mesh A vertices, 28 bytes each (cap +0x60, head +0x64, count +0x68) | same |
| +0x70 | float[16] | copy of the matrix the mesh was built with | 0x35cf30 |
| +0xb0 | u32 | copy of shape | |
| +0xb8 | ring | mesh B indices (count +0xc8): detail mesh with edge lines | 0x50a453-0x50a476 |
| +0xd0 | ring | mesh B vertices (count +0xe0) | same |
| +0xe8 | float[16] | matrix copy for mesh B | |
| +0x128 | u32 | shape copy for mesh B | |

A ring is `{T* data; u32 capacity; u32 head; u32 count}`; element i is `data[(head + i) % capacity]`.

Vertex, 28 bytes: `float pos[3]` at +0, `u32 colour` at +0xc (0xffffffff, a placeholder; the builder writes the paint
colour later), `float normal[3]` at +0x10.

### 1.2 Who builds them, and for which surfaces

Definition init 0x382310 loops over the visual ring (def+0x48) with r8 = 0, then over the buoyancy ring (def+0x60)
with r8b = 1, calling 0x35cf30(surface, ?, is_buoyancy) for every surface: **[asm]**

```
382af0  mov      eax, dword ptr [rdi + 0x54]
382af3  add      eax, ebx
382af5  xor      edx, edx
382af7  div      dword ptr [rdi + 0x50]
382afa  mov      rax, qword ptr [rdi + 0x48]
382afe  xor      r8d, r8d
382b01  mov      rcx, qword ptr [rax + rdx*8]
382b05  call     0x35cf30
382b0a  inc      ebx
382b0c  cmp      ebx, dword ptr [rdi + 0x58]
382b0f  jb       0x382af0
382b11  mov      ebx, r12d
382b14  cmp      dword ptr [rdi + 0x70], r12d
382b18  jbe      0x382b41
382b20  mov      eax, dword ptr [rdi + 0x6c]
382b23  add      eax, ebx
382b25  xor      edx, edx
382b27  div      dword ptr [rdi + 0x68]
382b2a  mov      rax, qword ptr [rdi + 0x60]
382b2e  mov      r8b, 1
382b31  mov      rcx, qword ptr [rax + rdx*8]
382b35  call     0x35cf30
```

So buoyancy surfaces also have rings +0x40 / +0x58. With the buoyancy flag set, 0x332040 appends a second, reversed
copy (duplicated vertices with negated normals, reversed index order), test at 0x3371ac
(`cmp byte ptr [rbp + 0x120], 0`). A buoyancy mesh therefore has twice the vertices; the first half is the outward
side. **[asm + emu]**

0x35cf30 builds `M = T(0.25 * surface.voxel) * R(turn)` and hands it to 0x332040 (mesh A) and 0x337460 (mesh B):

```
35cf4f  movss    xmm2, dword ptr [rip + 0x91f7a5]   ; ->c7c6fc f=0.25
35cf57  lea      rdx, [rsp + 0x70]
35cf5c  movd     xmm1, dword ptr [rcx]
35cf60  mov      rdi, rcx
35cf63  movss    xmm0, dword ptr [rip + 0x91faf9]   ; ->c7ca64 f=1
35cf6b  movzx    ebx, r8b
35cf6f  cvtdq2ps xmm1, xmm1
35cf72  mov      dword ptr [rsp + 0x3c], 0
35cf7a  mov      dword ptr [rsp + 0x4c], 0
35cf82  mov      dword ptr [rsp + 0x5c], 0
35cf8a  movss    dword ptr [rsp + 0x6c], xmm0
35cf90  movd     xmm0, dword ptr [rcx + 4]
35cf95  mulss    xmm1, xmm2
35cf99  cvtdq2ps xmm0, xmm0
35cf9c  movss    dword ptr [rsp + 0x60], xmm1
35cfa2  movd     xmm1, dword ptr [rcx + 8]
35cfa7  add      rcx, 0x14
35cfab  cvtdq2ps xmm1, xmm1
35cfae  mulss    xmm0, xmm2
35cfb2  mulss    xmm1, xmm2
35cfb6  movss    dword ptr [rsp + 0x64], xmm0
35cfbc  movss    dword ptr [rsp + 0x68], xmm1
35cfc2  call     0x182c10
35cfc7  mov      r8d, dword ptr [rdi + 0x3c]
35cfcb  lea      rcx, [rdi + 0x40]
35cfcf  mov      edx, dword ptr [rdi + 0x38]
35cfd2  lea      r9, [rsp + 0x30]
35cfd7  mov      byte ptr [rsp + 0x20], bl
35cfdb  movss    xmm0, dword ptr [rax]
35cfdf  movss    dword ptr [rsp + 0x30], xmm0
35cfe5  movss    xmm1, dword ptr [rax + 4]
35cfea  movss    dword ptr [rsp + 0x34], xmm1
35cff0  movss    xmm0, dword ptr [rax + 8]
35cff5  movss    dword ptr [rsp + 0x38], xmm0
35cffb  movss    xmm1, dword ptr [rax + 0xc]
35d000  movss    dword ptr [rsp + 0x40], xmm1
35d006  movss    xmm0, dword ptr [rax + 0x10]
35d00b  movss    dword ptr [rsp + 0x44], xmm0
35d011  movss    xmm1, dword ptr [rax + 0x14]
35d016  movss    dword ptr [rsp + 0x48], xmm1
35d01c  movss    xmm0, dword ptr [rax + 0x18]
35d021  movss    dword ptr [rsp + 0x50], xmm0
35d027  movss    xmm1, dword ptr [rax + 0x1c]
35d02c  movss    dword ptr [rsp + 0x54], xmm1
35d032  movss    xmm0, dword ptr [rax + 0x20]
35d037  movss    dword ptr [rsp + 0x58], xmm0
```

0x332040 takes the canonical polygon of the shape (section 3), transforms every vertex with M and every normal with
the rotation part, and writes indices `0,1,2` for a triangle and `0,1,2, 2,3,0` for a quad (shape 6 is built by hand
as `0,1,2, 2,1,3`). Transform at 0x332509-0x332595. **[asm]**

Check **[emu]**: for every shape 1, 2, 6..66 the first triangle gives `cross(b-a, c-a) . n = -|..|`, so triangles are
clockwise seen from outside, and the stored normal points out of the part.

The canonical polygon is in units of 0.125 m around the surface voxel centre (+-1 = the cell walls), so:

```
v_part = turn * (canonical * 0.125) + 0.25 * surface.voxel        (metres, part frame, origin = anchor voxel centre)
n_part = turn * canonical_normal
```

### 1.3 The mesh builder (0x509400): body position

Rotation: the component's int[9] rotation is turned into a float matrix by 0x182c10, translation is
`0.25 * component.voxel` (constant 0.25 at 0xc7c6fc): **[asm]**

```
5095ba  lea      r12, [r15 + 0x30]
5095be  lea      rdx, [rbp + 0x80]
5095c5  mov      rcx, r12
5095c8  call     0x182c10
5095cd  movss    xmm0, dword ptr [rax]
5095d1  movss    dword ptr [rbp], xmm0
5095d6  movss    xmm1, dword ptr [rax + 4]
5095db  movss    dword ptr [rbp + 4], xmm1
5095e0  movss    xmm0, dword ptr [rax + 8]
5095e5  movss    dword ptr [rbp + 8], xmm0
5095ea  movss    xmm1, dword ptr [rax + 0xc]
5095ef  movss    dword ptr [rbp + 0x10], xmm1
5095f4  movss    xmm0, dword ptr [rax + 0x10]
5095f9  movss    dword ptr [rbp + 0x14], xmm0
5095fe  movss    xmm1, dword ptr [rax + 0x14]
509603  movss    dword ptr [rbp + 0x18], xmm1
509608  movss    xmm0, dword ptr [rax + 0x18]
50960d  movss    dword ptr [rbp + 0x20], xmm0
509612  movss    xmm1, dword ptr [rax + 0x1c]
509617  movss    dword ptr [rbp + 0x24], xmm1
50961c  movss    xmm0, dword ptr [rax + 0x20]
509621  movss    dword ptr [rbp + 0x28], xmm0
509626  movd     xmm2, dword ptr [r15 + 0x20]
50962c  cvtdq2ps xmm2, xmm2
50962f  movd     xmm1, dword ptr [r15 + 0x1c]
509635  cvtdq2ps xmm1, xmm1
509638  mulss    xmm2, xmm7
50963c  mulss    xmm1, xmm7
509640  subss    xmm2, xmm6
509644  subss    xmm1, xmm6
509648  movd     xmm0, dword ptr [r15 + 0x18]
50964e  cvtdq2ps xmm0, xmm0
509651  mulss    xmm0, xmm7
509655  subss    xmm0, xmm6
509659  movss    dword ptr [rbp + 0x30], xmm0
50965e  movss    dword ptr [rbp + 0x34], xmm1
509663  movss    dword ptr [rbp + 0x38], xmm2
```

Per vertex, plain path (rings +0x40 / +0x58 chosen at 0x50acba-0x50acd3):

```
50a82b  movss    xmm5, dword ptr [rcx + 4]
50a830  movss    xmm4, dword ptr [rcx]
50a834  movss    xmm6, dword ptr [rcx + 8]
50a839  movss    xmm7, dword ptr [rbp + 0x18]
50a83e  mulss    xmm7, xmm5
50a842  movss    xmm0, dword ptr [rbp + 8]
50a847  mulss    xmm0, xmm4
50a84b  addss    xmm7, xmm0
50a84f  movss    xmm1, dword ptr [rbp + 0x28]
50a854  mulss    xmm1, xmm6
50a858  addss    xmm7, xmm1
50a85c  addss    xmm7, dword ptr [rbp + 0x38]
50a861  movss    xmm3, dword ptr [rbp + 0x14]
50a866  mulss    xmm3, xmm5
50a86a  movss    xmm0, dword ptr [rbp + 4]
50a86f  mulss    xmm0, xmm4
50a873  addss    xmm3, xmm0
50a877  movss    xmm1, dword ptr [rbp + 0x24]
50a87c  mulss    xmm1, xmm6
50a880  addss    xmm3, xmm1
50a884  addss    xmm3, dword ptr [rbp + 0x34]
50a889  movss    xmm2, dword ptr [rbp]
50a88e  mulss    xmm2, xmm4
50a892  movss    xmm0, dword ptr [rbp + 0x10]
50a897  mulss    xmm0, xmm5
50a89b  addss    xmm2, xmm0
50a89f  movss    xmm1, dword ptr [rbp + 0x20]
50a8a4  mulss    xmm1, xmm6
50a8a8  addss    xmm2, xmm1
50a8ac  addss    xmm2, dword ptr [rbp + 0x30]
50a8b1  movss    dword ptr [rsi], xmm2
50a8b5  movss    dword ptr [rsi + 4], xmm3
50a8ba  movss    dword ptr [rsi + 8], xmm7
```

That is, with `rot` the component's int[9] (stored by columns, `rot[0..2]` = image of part X):

```
body.x = rot[0]*v.x + rot[3]*v.y + rot[6]*v.z + 0.25*comp.voxel.x
body.y = rot[1]*v.x + rot[4]*v.y + rot[7]*v.z + 0.25*comp.voxel.y
body.z = rot[2]*v.x + rot[5]*v.y + rot[8]*v.z + 0.25*comp.voxel.z
normal = the same without the translation
```

The surface voxel is not added again here (it is already inside `v`). The result is metres in the body frame; divide
by 0.25 for voxel coordinates (cell centre at integers, walls at +-0.5).

Component fields used: voxel int[3] at +0x18, rotation int[9] at +0x30, definition pointer at +0x58, damage u32 at
+8, paint colours u32* at +0x70 with count at +0x78 (0x50ac38-0x50ac4b). The hull code reads the same voxel and
rotation:

```
4e602a  mov      r10d, dword ptr [rsi]
4e602d  mov      r12d, eax
4e6030  mov      r9d, dword ptr [rsi + 8]
4e6034  mov      r14d, r10d
4e6037  mov      r8d, dword ptr [rsi + 4]
4e603b  mov      ecx, r9d
4e603e  imul     ecx, dword ptr [r13 + 0x48]
4e6043  mov      esi, r8d
4e6046  imul     esi, dword ptr [r13 + 0x3c]
4e604b  mov      eax, r8d
4e604e  imul     r14d, dword ptr [r13 + 0x34]
4e6053  xor      r15d, r15d
4e6056  imul     eax, dword ptr [r13 + 0x40]
4e605b  imul     r8d, dword ptr [r13 + 0x44]
4e6060  add      esi, ecx
4e6062  mov      ecx, r10d
4e6065  imul     r10d, dword ptr [r13 + 0x38]
4e606a  imul     ecx, dword ptr [r13 + 0x30]
4e606f  add      r14d, eax
4e6072  mov      eax, r9d
4e6075  imul     r9d, dword ptr [r13 + 0x50]
4e607a  imul     eax, dword ptr [r13 + 0x4c]
4e607f  add      esi, ecx
4e6081  add      esi, dword ptr [r13 + 0x18]
4e6085  add      r14d, eax
4e6088  mov      dword ptr [rsp + 0x50], esi
4e608c  add      r14d, dword ptr [r13 + 0x1c]
4e6090  lea      ebx, [r8 + r10]
4e6094  add      ebx, r9d
4e6097  mov      dword ptr [rsp + 0x54], r14d
4e609c  add      ebx, dword ptr [r13 + 0x20]
```

Other facts about the builder **[asm]**:

- shape 0 is skipped (0x5096cb);
- a face is dropped when the neighbour cell `comp.voxel + rot*surf.voxel + rot*faceDir(orientation)` (lookup 0x50f100,
  0x50a260-0x50a3d9) hides it (test 0x513410, call at 0x50a3fb); so the rendered mesh has no inner faces, but the
  rings on the definition always hold every face;
- flag 1 selects mesh B (+0xb8 / +0xd0) at 0x50a453-0x50a476;
- special path: if the component's vtable slot +0x120 returns an object, that object's own surface ring (+0x2e8,
  buoyancy +0x300, voxels +0x318) is used, with shared meshes at base-def +0x1750 / +0x17c8 and
  `T(surf voxel) * R(turn)` applied at run time (0x50a5b3-0x50a67e). For the plain block class (vtable 0xc20728) slots
  +0xe0 and +0x120 are both 0x96200 (`xor eax, eax; ret`), so basic hull parts always take the plain path.

### 1.4 orientation, rotation -> turn (0x35d080) **[emu]**

Canonical +Y is the face normal. Images of canonical X and Z (Y in the header):

| o | Y -> | r0: X, Z | r1: X, Z | r2: X, Z | r3: X, Z |
|---|---|---|---|---|---|
| 0 | +x | -y, +z | -z, -y | +y, -z | +z, +y |
| 1 | -x | +y, +z | -z, +y | -y, -z | +z, -y |
| 2 | +y | +x, +z | -z, +x | -x, -z | +z, -x |
| 3 | -y | -x, +z | -z, -x | +x, -z | +z, +x |
| 4 | +z | +x, -y | +y, +x | -x, +y | -y, -x |
| 5 | -z | +x, +y | -y, +x | -x, -y | +y, -x |

All 24 are proper rotations. `turn[0..2]` = image of X, `[3..5]` of Y, `[6..8]` of Z.

### 1.5 Check against the part files **[emu]**

Building every visual surface of a part with the rules above and summing the enclosed volume gives closed solids of
the expected size (voxels): block 1, wedge 0.5, pyramid 1/6, inverse pyramid 5/6, wedge 1x2 1.0, wedge 1x4 2.0,
pyramid 1x2 1/3, pyramid 1x4 2/3, inverse pyramid 1x2 5/3, inverse pyramid 1x4 10/3, pyramid 2x2 2/3, pyramid 2x4 4/3,
pyramid 4x4 8/3, inverse pyramid 2x2 10/3, 2x4 20/3, 4x4 40/3. Example, the slope of `08_wedge_4.xml` (corners in
units of 0.125 m from the anchor voxel centre):

```
o=5 r=0 shape 23 voxel (0,0, 0): (-1, 0.5,-1) (1, 0.5,-1) (1, 1.0, 1) (-1, 1.0, 1)   n=(0, 0.970, -0.243)
o=5 r=0 shape 24 voxel (0,0,-1): (-1, 0.0,-3) (1, 0.0,-3) (1, 0.5,-1) (-1, 0.5,-1)
o=5 r=0 shape 25 voxel (0,0,-2): (-1,-0.5,-5) (1,-0.5,-5) (1, 0.0,-3) (-1, 0.0,-3)
o=5 r=0 shape 26 voxel (0,0,-3): (-1,-1.0,-7) (1,-1.0,-7) (1,-0.5,-5) (-1,-0.5,-5)
```

One straight 1:4 slope over four cells.

## 2. Mirrored parts

### 2.1 Eight variants per definition

0x4d4830 loops r13b = 0..7 (0x4d48a0-0x4d4a81): allocates 0x2d10 bytes, parses the XML through 0x37be90 with the loop
counter as flip mask, which stores it and runs the init: **[asm]**

```
37bf5a  movzx    eax, byte ptr [rbp + 0x4e0]
37bf61  mov      byte ptr [r14 + 0x40], al
```

After the loop the array of 8 pointers is copied into the first 0x40 bytes of each of the 8 objects:

```
4d4ac0  mov      rax, qword ptr [rdx]
4d4ac3  movups   xmmword ptr [rax], xmm3
4d4ac6  movups   xmmword ptr [rax + 0x10], xmm2
4d4aca  movups   xmmword ptr [rax + 0x20], xmm1
4d4ace  movups   xmmword ptr [rax + 0x30], xmm0
4d4ad2  lea      rdx, [rdx + 8]
4d4ad6  sub      r8, 1
4d4ada  jne      0x4d4ac0
```

So `def[0..7]` (the "first 8 pointers") are the variants indexed by absolute flip mask, the same table in every
variant, and `*(u8*)(def + 0x40)` is the variant's own mask. `def[0]` is the unmirrored part.

### 2.2 What the mask does

0x382310, 0x382943-0x382a18: bit0 -> flip X, bit1 -> flip Y, bit2 -> flip Z, one call to 0x38a210(def, fx, fy, fz)
per set bit; a diagonal scale is stored at def+0x7b0 / +0x7c4 / +0x7d8 and a parity byte at def+0x7f0. **[asm]**

```
382943  movzx    ecx, byte ptr [rdi + 0x40]
382947  movzx    edx, cl
38294a  and      dl, 1
38294d  movzx    ebx, cl
382950  movzx    esi, cl
382953  test     cl, 4
382956  mov      eax, 1
38295b  mov      r8d, 0xffffffff
382961  cmova    eax, r8d
382965  movd     xmm2, eax
382969  cvtdq2ps xmm2, xmm2
38296c  test     cl, 2
38296f  mov      eax, 1
382974  cmova    eax, r8d
382978  movd     xmm1, eax
38297c  cvtdq2ps xmm1, xmm1
38297f  not      ecx
382981  and      ecx, 1
382984  lea      eax, [rcx*2 - 1]
38298b  movd     xmm0, eax
38298f  cvtdq2ps xmm0, xmm0
382992  movss    dword ptr [rdi + 0x7b0], xmm0
38299a  mov      qword ptr [rdi + 0x7b4], r12
3829a1  mov      dword ptr [rdi + 0x7c0], r12d
3829a8  movss    dword ptr [rdi + 0x7c4], xmm1
```

0x38a210 -> 0x38ad70 rewrites every visual and buoyancy surface in place: voxel multiplied by the sign
(0x38ae9a-0x38aebe), orientation remapped (0x38aec2-0x38af55), a new rotation from 0x38b610, the shape replaced by
its mirror twin from 0x38b410 (0x38af6e-0x38af86), and turn recomputed with 0x35d080 (0x38afc9-0x38afd1). The meshes
are generated after that, from the mirrored data. **[asm]**

```
38ae9a  mov      eax, dword ptr [r14]
38ae9d  mov      r9, qword ptr [rbp + 0x48]
38aea1  imul     eax, dword ptr [r9]
38aea5  mov      dword ptr [r14], eax
38aea8  mov      eax, dword ptr [r14 + 4]
38aeac  imul     eax, dword ptr [r9 + 4]
38aeb1  mov      dword ptr [r14 + 4], eax
38aeb5  mov      eax, dword ptr [r14 + 8]
38aeb9  imul     eax, dword ptr [r9 + 8]
38aebe  mov      dword ptr [r14 + 8], eax
38af6e  mov      r8d, dword ptr [r14 + 0x38]
38af72  mov      ecx, dword ptr [r14 + 0x10]
38af76  call     0x38b610
38af7b  mov      dword ptr [rbp + 0x58], eax
38af7e  lea      rdx, [rbp + 0x58]
38af82  lea      rcx, [r14 + 0x38]
38af86  call     0x38b410
```

Consequences:

- turn stays a pure rotation; where a shape is not its own mirror image the shape id is swapped for its twin. The
  map inside 0x38b410 was not decoded. Shapes 39..42 and 59..62 appear in no basic part file and are the x-mirrored
  forms of 35..38 and 55..58 (normal x sign flipped), so they are the twins used by mirrored 2x4 pyramids
  **[inferred]**;
- the vertices in ring +0x58 of a mirrored variant are already mirrored, with correct winding.

### 2.3 Which variant a component uses

The component loader 0x51d200 reads the definition name ("d") and "t" (trans_index) through 0x51d830, then picks the
definition object whose name matches and whose mask byte equals t: **[asm]**

```
51d43b  cmp      r13d, dword ptr [rdi + 0x290]
51d442  jne      0x51d46a
51d444  mov      r8, r13
51d447  mov      rdx, qword ptr [rdi + 0x288]
51d44e  mov      rcx, r12
51d451  call     0xa526f0
51d456  test     eax, eax
51d458  jne      0x51d463
51d45a  movzx    eax, byte ptr [rdi + 0x40]
51d45e  cmp      dword ptr [rbp - 0x30], eax
51d461  je       0x51d4b6
51d463  mov      r8, qword ptr [rbp - 0x10]
```

So for a live component: `def = *(void**)(component + 0x58)`, `flips = *(u8*)(def + 0x40)`, and
`base = *(void**)def` (entry 0 of the table). The component rotation is not changed by t in the loader; it stays a
pure rotation **[inferred: nothing in 0x51d200 alters it; the hull code 0x38bcc0 only accepts signed permutations]**.

## 3. Shape table (sloped and partial faces)

- Table at RVA 0xdc8170 (.data, zero in the file), 67 entries of 0x70 bytes, filled by the static initialiser 0x83ef0:
  shapes 0..8 with the empty constructor 0x331230, triangles with 0x3312f0(entry, normal, v0, v1, v2), quads with
  0x331550(entry, normal, v0, v1, v2, v3). **[asm]**
- Entry: normal float3 +0, v0 +0xc, v1 +0x18, v2 +0x24, v3 +0x30, four inset vertices from +0x3c (helper 0x331800,
  used by the edge-line mesh), vertex count u32 +0x6c (3 or 4).
- Read in 0x332040: **[asm]**

```
33211a  imul     rcx, r15, 0x70
33211e  mov      qword ptr [rsp + 0x208], r13
332126  movaps   xmmword ptr [rsp + 0x1b0], xmm7
33212e  movaps   xmmword ptr [rsp + 0x1a0], xmm8
332137  movaps   xmmword ptr [rsp + 0x190], xmm9
332140  movups   xmm0, xmmword ptr [rcx + rdx + 0xdc8170]
```

- Count 0 (shapes 1..8) falls to a hand-written switch on shape-1 (jump table 0x337440; cases 0x33266b, 0x332c53,
  0x333057, 0x333a8b, 0x334f1a, 0x3363ac, 0x3369a4, 0x336cf9).

Because the table is filled at start-up, a mod can read it from the live process at `base + 0xdc8170 + 0x70*shape`
(for shapes 9..66), or simply read the finished vertices from the surface rings.

Canonical polygons, units of 0.125 m around the cell centre, canonical +Y = the face side. Shapes 1..8 from running
0x332040 **[emu]**, 9..66 decoded from the constructor arguments in 0x83ef0 **[asm]** (9, 23 and 66 cross-checked by
emulation). trans_type 0/1/2 made no difference to mesh A for shapes 6, 7, 8.

| shape | normal | vertices (x,y,z) |
|---|---|---|
| 1 | (0,1,0) | (-1,1,-1) (1,1,-1) (1,1,1) (-1,1,1) full face |
| 2 | (0,1,0) | (-1,1,-1) (1,1,-1) (-1,1,1) half face |
| 3 | | round pipe end, 25 vertices |
| 4, 5 | | connector faces, 12 vertices |
| 6 | (0,.7071,.7071) | (-1,1,-1) (1,1,-1) (-1,-1,1) (1,-1,1) wedge slope |
| 7 | (-.5774,.5774,.5774) | (-1,-1,-1) (1,1,-1) (1,-1,1) pyramid face |
| 8 | (-.5774,.5774,.5774) | (-1,-1,1) (-1,1,-1) (1,1,1) inverse pyramid face |

Shapes 9..20 lie in the plane y = 1, normal (0,1,0); listed as (x,z):

| shape | (x,z) vertices |
|---|---|
| 9 | (-1,-1) (1,-1) (1,0) (-1,1) |
| 10 | (-1,-1) (1,-1) (-1,0) |
| 11 | (-1,-1) (1,-1) (1,1) (-1,0) |
| 12 | (-1,-1) (1,-1) (1,0) |
| 13 | (-1,-1) (1,-1) (1,.5) (-1,1) |
| 14 | (-1,-1) (1,-1) (1,0) (-1,.5) |
| 15 | (-1,-1) (1,-1) (1,-.5) (-1,0) |
| 16 | (-1,-1) (1,-1) (-1,-.5) |
| 17 | (-1,-1) (1,-1) (1,1) (-1,.5) |
| 18 | (-1,-1) (1,-1) (1,.5) (-1,0) |
| 19 | (-1,-1) (1,-1) (1,0) (-1,-.5) |
| 20 | (-1,-1) (1,-1) (1,-.5) |

| shape | normal | vertices (x,y,z) |
|---|---|---|
| 21 | (0,.4472,.8944) | (-1,1,0) (1,1,0) (1,-1,1) (-1,-1,1) |
| 22 | same | (-1,1,-1) (1,1,-1) (1,-1,0) (-1,-1,0) |
| 23 | (0,.2425,.9701) | (-1,1,.5) (1,1,.5) (1,-1,1) (-1,-1,1) |
| 24 | same | (-1,1,0) (1,1,0) (1,-1,.5) (-1,-1,.5) |
| 25 | same | (-1,1,-.5) (1,1,-.5) (1,-1,0) (-1,-1,0) |
| 26 | same | (-1,1,-1) (1,1,-1) (1,-1,-.5) (-1,-1,-.5) |
| 27 | (-.6667,.3333,.6667) | (-1,-1,-1) (0,1,-1) (1,1,0) (1,-1,1) |
| 28 | same | (0,-1,-1) (1,1,-1) (1,-1,0) |
| 29 | (-.6963,.1741,.6963) | (-1,-1,-1) (-.5,1,-1) (1,1,.5) (1,-1,1) |
| 30 | same | (-.5,-1,-1) (0,1,-1) (1,1,0) (1,-1,.5) |
| 31 | same | (0,-1,-1) (.5,1,-1) (1,1,-.5) (1,-1,0) |
| 32 | same | (.5,-1,-1) (1,1,-1) (1,-1,-.5) |
| 33 | (-.4082,.8165,-.4082) | (1,0,-1) (1,1,1) (-1,0,1) (-1,-1,-1) |
| 34 | same | (1,0,1) (-1,-1,1) (1,-1,-1) |
| 35 | (-.4364,.8729,-.2182) | (-1,0,1) (-1,-.5,-1) (1,.5,-1) (1,1,1) |
| 36 | same | (-1,-.5,1) (-1,-1,-1) (1,0,-1) (1,.5,1) |
| 37 | same | (-1,-1,1) (0,-1,-1) (1,-.5,-1) (1,0,1) |
| 38 | same | (0,-1,1) (1,-1,-1) (1,-.5,1) |
| 39 | (.4364,.8729,-.2182) | (-1,1,1) (-1,.5,-1) (1,-.5,-1) (1,0,1) |
| 40 | same | (-1,.5,1) (-1,0,-1) (1,-1,-1) (1,-.5,1) |
| 41 | same | (-1,0,1) (-1,-.5,-1) (0,-1,-1) (1,-1,1) |
| 42 | same | (-1,-.5,1) (-1,-1,-1) (0,-1,1) |
| 43 | (-.2357,.9428,-.2357) | (1,.5,-1) (1,1,1) (-1,.5,1) (-1,0,-1) |
| 44 | same | (1,0,-1) (1,.5,1) (-1,0,1) (-1,-.5,-1) |
| 45 | same | (1,-.5,-1) (1,0,1) (-1,-.5,1) (-1,-1,-1) |
| 46 | same | (1,-.5,1) (-1,-1,1) (1,-1,-1) |
| 47 | (-.6667,.3333,.6667) | (0,1,1) (-1,-1,1) (-1,1,0) |
| 48 | same | (1,1,1) (0,-1,1) (-1,-1,0) (-1,1,-1) |
| 49 | (-.6963,.1741,.6963) | (-.5,1,1) (-1,-1,1) (-1,1,.5) |
| 50 | same | (0,1,1) (-.5,-1,1) (-1,-1,.5) (-1,1,0) |
| 51 | same | (.5,1,1) (0,-1,1) (-1,-1,0) (-1,1,-.5) |
| 52 | same | (1,1,1) (.5,-1,1) (-1,-1,-.5) (-1,1,-1) |
| 53 | (-.4082,.8165,-.4082) | (-1,0,1) (-1,-1,-1) (1,0,-1) (1,1,1) |
| 54 | same | (1,1,-1) (-1,1,1) (-1,0,-1) |
| 55 | (-.4364,.8729,-.2182) | (1,0,-1) (1,.5,1) (-1,-.5,1) (-1,-1,-1) |
| 56 | same | (1,.5,-1) (1,1,1) (-1,0,1) (-1,-.5,-1) |
| 57 | same | (1,1,-1) (0,1,1) (-1,.5,1) (-1,0,-1) |
| 58 | same | (0,1,-1) (-1,1,1) (-1,.5,-1) |
| 59 | (.4364,.8729,-.2182) | (1,-1,-1) (1,-.5,1) (-1,.5,1) (-1,0,-1) |
| 60 | same | (1,-.5,-1) (1,0,1) (-1,1,1) (-1,.5,-1) |
| 61 | same | (1,0,-1) (1,.5,1) (0,1,1) (-1,1,-1) |
| 62 | same | (1,.5,-1) (1,1,1) (0,1,-1) |
| 63 | (-.2357,.9428,-.2357) | (-1,-.5,1) (-1,-1,-1) (1,-.5,-1) (1,0,1) |
| 64 | same | (-1,0,1) (-1,-.5,-1) (1,0,-1) (1,.5,1) |
| 65 | same | (-1,.5,1) (-1,0,-1) (1,.5,-1) (1,1,1) |
| 66 | same | (-1,1,1) (-1,.5,-1) (1,1,-1) |

Which shapes the hull parts use (visual surfaces in the XML files, besides 1 and 2):

| part | side faces | slope |
|---|---|---|
| wedge 1x1 / pyramid 1x1 / inverse pyramid 1x1 | | 6 / 7 / 8 |
| wedge 1x2 | 9-12 | 21, 22 |
| wedge 1x4 | 13-20 | 23-26 |
| pyramid 1x2 | 9-12 | 27, 28 |
| pyramid 1x4 | 13-20 | 29-32 |
| inverse pyramid 1x2 | 9-12 | 47, 48 |
| inverse pyramid 1x4 | 13-20 | 49-52 |
| pyramid 2x2 | 9-12 | 33, 34 |
| pyramid 2x4 | 9, 10, 17-20 | 35-38 |
| pyramid 4x4 | 13-20 | 43-46 |
| inverse pyramid 2x2 | 9-12 | 53, 54 |
| inverse pyramid 2x4 | 11-16 | 55-58 |
| inverse pyramid 4x4 | 13-20 | 63-66 |

Surface normal helper 0x35bd00(surface, out): byte table 0x35c284 maps shape -> class, jump table 0x35c258. Class 0
(shapes 0-5 and 9-20) returns the plain face direction of the orientation; the other classes return
`turn * canonical normal` with the normals of the table above. **[asm]**

## 4. Buoyancy surfaces -> the 58 hull face slots

### 4.1 Path

Hull build 0x4ec370(X = body+0x6e0, ...), called at 0x50d2d0 with rcx = body+0x6e0 and r9 = body+0x350, runs
0x4e9c00 over the components. For each component it takes the buoyancy ring (def+0x60, or the vtable +0x120
override) and calls 0x4e5e90(X, component, surface) per buoyancy surface (0x4e9ccb-0x4e9cf4). **[asm]**

0x4e5e90:

- `C = comp.rot x surf.turn` (0x182db0);
- cell = `comp.voxel + rot * surf.voxel` (listing in 1.3);
- integer normal = 0x35bd00(surface) rotated by comp.rot, scaled so its smallest non-zero part is 1, rounded;
- picker 0x4e62b0(&C, shape, &intNormal, &slotA, &slotB) returns 0, 1 or 2 slots;
- every slot is stored with 0x4e5800(X, &cell, slot, 0, 0); for slots 0..0x1d the neighbour cell
  (cell + 0x3549a0(slot)) also gets the opposite slot 0x354f60(slot).

0x4e5800 keeps the cells in a tree at X+0x660 (= body+0xd40, lookup 0x944be0) and a ring at X+0x630 (= body+0xd10).
A cell record is 0x20 bytes: `u64 face mask` +0, `u64` +8, `int voxel[3]` +0x10; the bit is set with
`bts rax, slot` at 0x4e5a23. **[asm]**

The picker's switch (jump table 0x4e6948, index = shape - 1): shape 1 -> 0x4e62dd, shape 2 -> 0x4e680b,
shape 3 -> 0x4e693d (returns 0), shapes 4 and 5 -> 0x4e62dd (same as shape 1), shape 6 -> 0x4e6370,
shape 7 -> 0x4e6577, shape 8 -> 0x4e66c1. Shapes above 8 are not handled: no hull face. **[asm]**

### 4.2 Slot tables **[emu of 0x354c70 (normal), 0x3549a0 (neighbour offset), 0x354f60 (opposite), 0x354860 (area)]**

| slots | what | normal | opposite |
|---|---|---|---|
| 0-5 | full cell faces | +x, -x, +y, -y, +z, -z | 1, 0, 3, 2, 5, 4 |
| 6-11, 12-17, 18-23, 24-29 | quarter faces, 4 per face | +x, -x, +y, -y, +z, -z in each group | 6-7, 8-9, 10-23, 11-22, 12-25, 13-24, 14-27, 15-26, 16-17, 18-19, 20-21, 28-29 |
| 30-41 | diagonal planes (wedge) | 30 (0,1,-1) 31 (-1,1,0) 32 (0,1,1) 33 (1,1,0) 34 (1,0,-1) 35 (-1,0,-1) 36 (0,-1,1) 37 (1,-1,0) 38 (0,-1,-1) 39 (-1,-1,0) 40 (-1,0,1) 41 (1,0,1), each /sqrt2 | slot +-6 (30-36, 31-37, 32-38, 33-39, 34-40, 35-41) |
| 42-49 | corner planes | 42 (1,1,-1) 43 (-1,1,-1) 44 (-1,1,1) 45 (1,1,1) 46 (-1,-1,1) 47 (1,-1,1) 48 (1,-1,-1) 49 (-1,-1,-1), each /sqrt3 | 42+k -> 50+k |
| 50-57 | corner planes | 50 (-1,-1,1) 51 (1,-1,1) 52 (1,-1,-1) 53 (-1,-1,-1) 54 (1,1,-1) 55 (-1,1,-1) 56 (-1,1,1) 57 (1,1,1), each /sqrt3 | 50+k -> 42+k |

The neighbour offset of a slot is its integer normal direction.

Area per slot, 0x354860 (callers 0x4eaf58, 0x4eba5c, 0x4f4832): class byte table at 0x354960, jump table 0x354950.
**[asm]**

```
3548b8  movsxd   rax, dword ptr [rbx]
3548bb  cmp      eax, 0x39
3548be  ja       0x35493a
3548c0  lea      rdx, [rip - 0x3548c7]   ; ->0
3548c7  movzx    eax, byte ptr [rdx + rax + 0x354960]
3548cf  mov      ecx, dword ptr [rdx + rax*4 + 0x354950]
3548d6  add      rcx, rdx
3548d9  jmp      rcx
3548db  movss    xmm0, dword ptr [rip + 0x927c79]   ; ->c7c55c f=0.0625
3548e3  movaps   xmm6, xmmword ptr [rsp + 0x30]
3548e8  movaps   xmm7, xmmword ptr [rsp + 0x20]
3548ed  add      rsp, 0x40
3548f1  pop      rbx
3548f2  ret
3548f3  movss    xmm0, dword ptr [rip + 0x927b0d]   ; ->c7c408 f=0.015625
3548fb  movaps   xmm6, xmmword ptr [rsp + 0x30]
354900  movaps   xmm7, xmmword ptr [rsp + 0x20]
354905  add      rsp, 0x40
354909  pop      rbx
35490a  ret
35490b  movaps   xmm0, xmm7
35490e  movaps   xmm6, xmmword ptr [rsp + 0x30]
354913  movaps   xmm7, xmmword ptr [rsp + 0x20]
354918  add      rsp, 0x40
35491c  pop      rbx
35491d  ret
35491e  mulss    xmm0, xmm6
354922  mulss    xmm0, dword ptr [rip + 0x927ee6]   ; ->c7c810 f=0.5
```

| slots | value returned (m^2) | true area of the polygon |
|---|---|---|
| 0-5 | 0.0625 | 0.0625 (full face) |
| 6-29 | 0.015625 | 0.015625 (quarter face) |
| 30-41 | 0.125 | 0.0884 (0.25 x 0.3536) |
| 42-57 | 0.0884 | 0.0541 (equilateral, side 0.3536) |

The game's own numbers for the diagonal and corner slots are larger than the real polygon areas; take the real
geometry from the vertices if true area matters.

Each slot also has a 3x3 integer frame, table at RVA 0xdd9f20 (0x24 bytes per slot, 58 entries, filled at first use
by 0x355900 from 0x3552b0(slot)). For slots 0-5 it is the turn for (orientation = slot, rotation 0); for the quarter
slots 6-29 it is one of the 24 turns of section 1.4: **[emu of 0x3552b0]**

| slot | o, r | slot | o, r | slot | o, r | slot | o, r |
|---|---|---|---|---|---|---|---|
| 6 | 0, 0 | 12 | 0, 1 | 18 | 0, 2 | 24 | 0, 3 |
| 7 | 1, 0 | 13 | 1, 1 | 19 | 1, 2 | 25 | 1, 3 |
| 8 | 2, 0 | 14 | 2, 1 | 20 | 2, 2 | 26 | 2, 3 |
| 9 | 3, 0 | 15 | 3, 1 | 21 | 3, 2 | 27 | 3, 3 |
| 10 | 4, 0 | 16 | 4, 1 | 22 | 4, 2 | 28 | 4, 3 |
| 11 | 5, 0 | 17 | 5, 1 | 23 | 5, 2 | 29 | 5, 3 |

So quarter slot = `6 + orientation + 6 * rotation`, for the turn `C` of the quarter.

### 4.3 Rules per shape **[emu of 0x4e5e90 with 0x4e5800 hooked; all 24 (o, r), component rotation identity, and a spot check with a rotated component that gave the result of the composed turn C]**

Let `C = comp.rot x surf.turn`, and (o, r) the orientation/rotation whose turn equals C (for an unrotated component
simply the surface's own o and r).

- **Shape 1 (full face)**: slot `o` in the cell, and the opposite slot in the neighbour cell `cell + normal`.
  Rotation r does not matter. Shapes 4 and 5 take the same branch.
- **Shape 2 (half face)**: two quarter slots, `6 + o + 6*r` and `6 + o + 6*((r+1) % 4)`, each also mirrored into the
  neighbour cell as its opposite slot. Code at 0x4e680b-0x4e693c:

  ```
4e6885  call     0x355900
4e688a  mov      ecx, ebx
4e688c  add      rcx, 0x88
4e6893  lea      rcx, [rcx + rcx*8]
4e6897  mov      r8d, dword ptr [rax + rcx*4 + 0x18]
4e689c  mov      edx, dword ptr [rax + rcx*4 + 0x1c]
4e68a0  neg      r8d
4e68a3  mov      r9d, dword ptr [rax + rcx*4 + 0x20]
4e68a8  neg      edx
4e68aa  imul     esi, r8d
4e68ae  neg      r9d
4e68b1  imul     ebp, r9d
4e68b5  mov      eax, edx
4e68b7  imul     eax, edi
4e68ba  mov      rdi, qword ptr [rsp + 0x60]
4e68bf  add      ebp, esi
4e68c1  mov      rsi, qword ptr [rsp + 0x58]
4e68c6  add      ebp, eax
4e68c8  neg      ebp
4e68ca  cmp      ebp, 1
4e68cd  jne      0x4e68d7
4e68cf  lea      ecx, [rbp + 5]
4e68d2  lea      eax, [rbp + 0xb]
4e68d5  jmp      0x4e690d
4e68d7  cmp      ebp, -1
4e68da  jne      0x4e68e4
4e68dc  lea      ecx, [rbp + 0x13]
4e68df  lea      eax, [rbp + 0x19]
4e68e2  jmp      0x4e690d
4e68e4  imul     edx, r13d
4e68e8  imul     r15d, r8d
4e68ec  imul     r12d, r9d
4e68f0  add      edx, r15d
4e68f3  add      edx, r12d
4e68f6  cmp      edx, 1
4e68f9  jne      0x4e6903
4e68fb  lea      ecx, [rdx + 0xb]
4e68fe  lea      eax, [rdx + 0x11]
4e6901  jmp      0x4e690d
4e6903  mov      ecx, 0x18
4e6908  mov      eax, 6
4e690d  mov      r15, qword ptr [rsp + 0x20]
4e6912  lea      edx, [rax + rbx]
4e6915  mov      r13, qword ptr [rsp + 0x28]
4e691a  add      ecx, ebx
4e691c  mov      r12, qword ptr [rsp + 0x30]
4e6921  mov      eax, 2
4e6926  mov      rbp, qword ptr [rsp + 0x50]
4e692b  mov      dword ptr [r14], ecx
  ```

  (`rax + (face + 0x88) * 0x24 + 0x18` is the third row of that face slot's frame in the table at 0xdd9f20; it is
  compared with rows of C to choose the quarter pair `face + 6, face + 12`, `+ 18, + 24`, `+ 12, + 18` or
  `+ 24, + 6`.)

  Table for an unrotated component (own cell slots; neighbour gets the opposite of each):

  | o | r0 | r1 | r2 | r3 |
  |---|---|---|---|---|
  | 0 | 6, 12 | 12, 18 | 18, 24 | 24, 6 |
  | 1 | 7, 13 | 13, 19 | 19, 25 | 25, 7 |
  | 2 | 8, 14 | 14, 20 | 20, 26 | 26, 8 |
  | 3 | 9, 15 | 15, 21 | 21, 27 | 27, 9 |
  | 4 | 10, 16 | 16, 22 | 22, 28 | 28, 10 |
  | 5 | 11, 17 | 17, 23 | 23, 29 | 29, 11 |

  The canonical half face covers the -x and -z quarters of the face (triangle (-1,-1) (1,-1) (-1,1) in x,z), so the
  quarter of frame C is the one towards `C * (0,0,-1)`: triangle (-1,1,-1) (1,1,-1) (0,1,0) in the canonical frame
  **[inferred from the pairing above]**.
- **Shape 6 (wedge slope)**: the diagonal slot whose normal is `C * (0,1,1)/sqrt2`, plus its opposite slot (+-6),
  both in the same cell, no neighbour cell.

  | o | r0 | r1 | r2 | r3 |
  |---|---|---|---|---|
  | 0 | 41, 35 | 37, 31 | 34, 40 | 33, 39 |
  | 1 | 40, 34 | 31, 37 | 35, 41 | 39, 33 |
  | 2 | 32, 38 | 33, 39 | 30, 36 | 31, 37 |
  | 3 | 36, 30 | 39, 33 | 38, 32 | 37, 31 |
  | 4 | 36, 30 | 41, 35 | 32, 38 | 40, 34 |
  | 5 | 30, 36 | 34, 40 | 38, 32 | 35, 41 |

- **Shape 7 (pyramid face)**: the slot in 42-49 whose normal is `C * (-1,1,1)/sqrt3`, plus slot+8, same cell.

  | o | r0 | r1 | r2 | r3 |
  |---|---|---|---|---|
  | 0 | 45, 53 | 47, 55 | 48, 56 | 42, 50 |
  | 1 | 46, 54 | 44, 52 | 43, 51 | 49, 57 |
  | 2 | 44, 52 | 45, 53 | 42, 50 | 43, 51 |
  | 3 | 47, 55 | 46, 54 | 49, 57 | 48, 56 |
  | 4 | 46, 54 | 47, 55 | 45, 53 | 44, 52 |
  | 5 | 43, 51 | 42, 50 | 48, 56 | 49, 57 |

- **Shape 8 (inverse pyramid face)**: the slot in 50-57 whose normal is `C * (-1,1,1)/sqrt3`, plus slot-8, same cell.

  | o | r0 | r1 | r2 | r3 |
  |---|---|---|---|---|
  | 0 | 57, 49 | 51, 43 | 52, 44 | 54, 46 |
  | 1 | 50, 42 | 56, 48 | 55, 47 | 53, 45 |
  | 2 | 56, 48 | 57, 49 | 54, 46 | 55, 47 |
  | 3 | 51, 43 | 50, 42 | 53, 45 | 52, 44 |
  | 4 | 50, 42 | 51, 43 | 57, 49 | 56, 48 |
  | 5 | 55, 47 | 54, 46 | 52, 44 | 53, 45 |

  So the first slot tells pyramid (42-49) from inverse pyramid (50-57); the second slot of each pair is the back side
  of the same plane.

### 4.4 Long parts have no sloped hull faces

In the XML files the buoyancy surfaces of the long parts are flat faces only:

| part | buoyancy surfaces (shape: count) |
|---|---|
| block | 1: 6 |
| wedge 1x1 | 1: 2, 2: 2, 6: 1 |
| pyramid 1x1 | 2: 3, 7: 1 |
| inverse pyramid 1x1 | 1: 3, 2: 3, 8: 1 |
| wedge 1x2 / 1x4 | 1: 5 / 1: 9 (wedge 1x4: side walls only on the two tall cells) |
| pyramid 1x2 / 1x4 | 1: 2, 2: 1 / 1: 4, 2: 1 |
| inverse pyramid 1x2 / 1x4 | 1: 7, 2: 1 / 1: 13, 2: 1 |
| pyramid 2x2 / 2x4 / 4x4 | 1: 3, 2: 2 / 1: 7 / 1: 10, 2: 4 |
| inverse pyramid 2x2 / 2x4 / 4x4 | 1: 11, 2: 2 / 1: 21 / 1: 34, 2: 4 |

So the hull store has no slot at all for the slope of a long wedge or pyramid; it sees them as a stair of full and
half faces. The visual surfaces (section 3) are the only place the true slope exists.

Other users of the picker: 0x4f5900(hull, ctx = body+0x6e0, component), per buoyancy surface it calls 0x4f70a0 with
the neighbour cell and the opposite slot; called from a deferred queue loop at 0x5aed90-0x5aedca.

## 5. Destroyed parts

- Damage setter (block vtable 0xc20728, slot +0x20): **[asm]**

```
38bfd0  mov      eax, 0x32
38bfd5  cmp      edx, eax
38bfd7  cmovb    eax, edx
38bfda  mov      dword ptr [rcx + 8], eax
```

  The counter at component+8 stops at 50 (0x32). No other slot of that vtable writes component+8 or +0xc, and no
  compare of `[reg+8]` with 0x32 exists in the code section (byte-pattern scan), so nothing tests "damage == 50".
- The mesh builder 0x509400 never reads component+8 on the plain path. The overlay builder 0x5080a0 writes
  `min(damage, 255)` into the vertex colour byte (0x509337-0x509348). So damage only changes the look.
- Damage function 0x504250: adds the hit amount through vtable +0x20 (0x504cd4); parts with damage < 5 get overlay
  bounds (0x504b9b). For cells next to the hit: **[asm]**

```
50505a  cmp      dword ptr [rax + 8], 0
50505e  jbe      0x50511e
505064  mov      rax, qword ptr [rax + 0x58]
505068  cmp      dword ptr [rax + 0x2ac], 0
50506f  jne      0x50511e
```

  i.e. component damage > 0 and `def+0x2ac == 0` (the definition "type" field; type 0 = plain block) -> the part is
  pushed to a list from 0x4fc6f0 **[inferred: the hole / leak list]**. The threshold is damage > 0, not 50.
- 0x504030(body, float pos[3]) (callers 0x503ed3 and 0x8c77f3): cell = round(4 * (pos + body+0x6c8)); looks the cell
  up in the hull tree body+0xd40 and, for every set bit i of its face mask, calls
  0x4f70a0(body+0x11c0, body+0x6e0, &cell, i): **[asm]**

```
504154  test     rbp, rbp
504157  je       0x50420a
50415d  movsxd   rcx, r15d
504160  mov      r9, r12
504163  sar      rcx, 0x3f
504167  mov      eax, 0x20
50416c  and      rcx, 0xfffffffffffffff8
504170  shr      r9, 0x20
504174  add      rcx, 8
504178  movsxd   rdx, r14d
50417b  sar      rdx, 0x3f
50417f  and      rdx, 0xffffffffffffffe0
504183  mov      dword ptr [rsp + 0x20], 0x200
50418b  test     r9d, r9d
50418e  cmovns   rax, r8
504192  lea      r8, [rcx + rbp]
504196  add      r8, rdx
504199  lea      rcx, [rsi + 0xd40]
5041a0  add      r8, rax
5041a3  lea      rdx, [rsp + 0x50]
5041a8  xor      eax, eax
5041aa  test     r15d, r15d
5041ad  cmovs    eax, r10d
5041b1  mov      dword ptr [rsp + 0x40], eax
5041b5  xor      eax, eax
5041b7  test     r9d, r9d
5041ba  lea      r9, [rsp + 0x40]
5041bf  cmovs    eax, r10d
5041c3  mov      dword ptr [rsp + 0x44], eax
5041c7  xor      eax, eax
5041c9  test     r14d, r14d
5041cc  cmovs    eax, r10d
5041d0  mov      dword ptr [rsp + 0x48], eax
5041d4  call     0x944be0
5041d9  test     rax, rax
5041dc  je       0x5041fe
5041de  test     qword ptr [rax], rbx
5041e1  jbe      0x5041fe
5041e3  lea      rdx, [rsi + 0x6e0]
5041ea  mov      r9d, edi
5041ed  lea      rcx, [rsi + 0x11c0]
5041f4  lea      r8, [rsp + 0x30]
5041f9  call     0x4f70a0
5041fe  mov      r10d, 0xfffffe00
504204  mov      r8d, 0x30
50420a  inc      edi
50420c  rol      rbx, 1
50420f  cmp      edi, 0x3a
504212  jb       0x504154
```

  So hull faces are opened per hull cell, by hit position, independent of the component's damage counter. 0x4f70a0
  walks the entries of the ring at ctx+0x848 (count +0x858), checks the same slot bit in each entry's cell tree
  (entry+0x98) and then works on 0x68-byte records of the first argument; what it finally writes was not read to the
  end **[not determined]**.

Answer for a mod: a part is never "gone" in the component list. To treat damaged hull as open, use either
`*(u32*)(component + 8) > 0` (what the game itself uses near a hit, for type-0 parts) or your own threshold up to 50;
there is no game state that says "destroyed".

## 6. Recipe for the mod

```
def   = *(void**)(component + 0x58)            // already the mirrored variant; flips = *(u8*)(def + 0x40)
ring  = def + 0x48                             // visual surfaces: {Surface** data; u32 cap; u32 head; u32 count}
                                               // (def + 0x60 = buoyancy surfaces, same layout)
for each surface s (pointer) in ring:
    if *(u32*)(s + 0x38) == 0: skip            // shape 0
    verts = ring at s + 0x58 (28-byte items, count at s + 0x68)
    idx   = ring at s + 0x40 (u16 items,  count at s + 0x50)
    for each vertex v:
        body = rot * v.pos + 0.25 * comp.voxel         // rot = int[9] at component + 0x30, by columns
                                                       // comp.voxel = int[3] at component + 0x18
        voxel_coords = body / 0.25
```

The rings at def+0x48 and def+0x60 hold pointers to surfaces: `mov rax, [rdi+0x48]; mov rcx, [rax+rdx*8]` with
capacity +0x50, head +0x54, count +0x58 (buoyancy: data +0x60, capacity +0x68, head +0x6c, count +0x70), listing in
1.2. **[asm]**

## 7. Open points

- 0x38b410 (mirror twin of a shape, see 2.2) and 0x38b610 (mirrored rotation) were not decoded; the result is visible in the
  variant's surfaces anyway.
- 0x4f70a0 not read to the end (section 5).
- The second u64 of a hull cell record (+8) and the last two arguments of 0x4e5800 were not identified.
- Component offsets +0x18 (voxel) and +0x30 (rotation) are those used by 0x4e5e90 and the mesh builder for the plain
  block class; other component classes were not checked.
