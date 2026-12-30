# make_checks.py: writes src/checks.inc (bytes of the game code the mod relies on, build 0x6b21ad68) and src/slots.inc
# (the game's 58 hull face slots, from test/build/slots.txt, which test/slots_test.exe prints).
import os, sys, pefile
root = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
exe = sys.argv[1] if len(sys.argv) > 1 else 'D:/Steam/steamapps/common/Stormworks/stormworks64.exe'
pe = pefile.PE(exe, fast_load=True)
assert pe.FILE_HEADER.TimeDateStamp == 0x6b21ad68, 'other game build'
# rva, bytes, expected start (hex), note. Never the first bytes of a function: another mod may have hooked it.
WANT = [
    (0x4f0b1a, 12, '488d95c0000000e8', 'the tick calls the walk with its ctx'),
    (0x4f07e6, 7, '488d86b80a0000', 'ctx starts with the force ring at W+0xab8'),
    (0x9a797e, 5, 'e8', 'the walk calls the leaf'),
    (0x9a7a7e, 5, 'e8', 'and here'),
    (0x9a7b8e, 5, 'e8', 'and here'),
    (0x4f1f60, 11, 'f30f1007', 'the leaf: a slot counts from 1e-5 m2'),
    (0x4f204c, 9, 'f3410f5c8f88000000', 'a face middle minus the centre of mass at ctx+0x84'),
    (0x4f20f6, 13, '488d542440498bcfe8', None),
    (0x4f210d, 3, '83fb3a', '58 slots'),
    (0x4f2bff, 8, 'f30f59bb90000000', 'the face force: mass at ctx+0x90 for its cap'),
    (0x50d2b4, 28, '488d9798030000', 'the builder gets body+0x398, +0x3b0, +0x6e0, +0x350'),
    (0x4ec49d, 7, '498d8fc8000000', 'the hull tree at W+0xc8'),
    (0x4ec4b5, 4, '488d5108', 'its root node at +8'),
    (0x94c696, 5, 'b938040000', 'a node is 0x438 bytes'),
    (0x4e9c69, 5, 'e8', 'the builder clears first'),
    (0x4e9c85, 17, '8b430c', 'parts: a ring of pointers'),
    (0x4e9ca6, 12, '488b07488bcfff9020010000', 'a part may bring its own water sheets'),
    (0x4e9cc3, 8, '488b775848', 'else its definition +0x60'),
    (0x4e9d04, 11, '4c8b6758', 'voxels = definition +0xa8'),
    (0x4e9d41, 12, '486bc83c', 'a voxel is 0x3c bytes, sides at +0x38'),
    (0x4e5ecd, 12, '488d55af4983c014', 'a sheet turns by part +0x30 and its own +0x14'),
    (0x4e5ffc, 3, '8b5638', "a sheet's shape at +0x38"),
    (0x4e6025, 5, 'e8', 'shape and direction to slots'),
    (0x4e603e, 8, '410faf4d48', 'place = part voxel + turn * sheet voxel'),
    (0x4e6081, 4, '41037518', None),
    (0x35bd1f, 4, '48634138', "a surface's normal by its shape"),
    (0x35bd29, 3, '83f842', 'for shapes up to 66'),
    (0x50d2a3, 7, '4c8d87c8120000', 'doors: the ring at body+0x12c8'),
    (0x4ea151, 12, '458b7d64478d343f418b7560', "a door's base cell at +0x5c"),
    (0x4ea168, 9, '458b6554458bcc450f', 'its size across at +0x54'),
    (0x4ea6a3, 13, '450faf5744448bcf450faf4f40', 'cell = base + a * side (+0x3c) + b * up (+0x48)'),
    (0x4ea6ec, 8, '4d8d4730458b7008', 'the panel looks along +0x30'),
    (0x4ea7cb, 4, '413b5f58', 'its size up at +0x58, counted to and with'),
]
out = []
bad = False
for rva, n, start, note in WANT:
    b = pe.get_data(rva, n)
    if not (start is None or b.hex().startswith(start)): print('MISMATCH', hex(rva), b.hex(), start); bad = True
    out.append('    {0x%x, %d, {%s}},%s' % (rva, n, ', '.join('0x%02x' % x for x in b), ' // ' + note if note else ''))
assert not bad
open(os.path.join(root, 'src', 'checks.inc'), 'w').write('\n'.join(out) + '\n')
rows = [l.split() for l in open(os.path.join(root, 'test', 'build', 'slots.txt'))]
assert len(rows) == 58 and all(len(r) == 9 for r in rows)
open(os.path.join(root, 'src', 'slots.inc'), 'w').write(
    '// slot: unit normal, middle from the voxel middle in voxels (the game keeps it as twice the metres)\n' +
    '\n'.join('    {{%sf, %sf, %sf}, {%.5ff, %.5ff, %.5ff}},' % (r[1], r[2], r[3], float(r[6]) * 2, float(r[7]) * 2, float(r[8]) * 2) for r in rows) + '\n')
print('wrote', len(out), 'checks and 58 slots')
