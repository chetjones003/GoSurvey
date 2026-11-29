"""Point-cloud half of the AutoCAD transform oracle (issue #1700). Driven by run-pointcloud-oracle.ps1.

AutoCAD cannot entmake a point cloud, and the console cannot POINTCLOUDATTACH without a real scan,
so this splices an ACDBPOINTCLOUDEX entity and its POINTCLOUDDEFEX definition into a DXF the
console wrote (`splice`), and reads each case's placement back out of the DXF AutoCAD saves after the
command (`read`). The definition names no real file: MOVE, ROTATE and SCALE act on the placement
(groups 12 and 210/211/212) alone.
"""
import glob
import os
import sys


def load_pairs(path):
    lines = open(path, 'rb').read().decode('utf-8', 'replace').replace('\r\n', '\n').split('\n')
    return [(lines[i].strip(), lines[i + 1]) for i in range(0, len(lines) - 1, 2)]


def find(pairs, pred, start=0):
    for i in range(start, len(pairs)):
        if pred(i, pairs[i]):
            return i
    raise SystemExit('DXF layout not recognised')


def splice(base, out):
    pairs = load_pairs(base)
    hs = find(pairs, lambda i, p: p == ('9', '$HANDSEED'))
    seed = int(pairs[hs + 1][1].strip(), 16)
    h_dict, h_def, h_ent = seed, seed + 1, seed + 2
    pairs[hs + 1] = ('5', '%X' % (seed + 3))

    ms = find(pairs, lambda i, p: p[0] == '2' and p[1].strip() == '*Model_Space' and
              any(pairs[j] == ('0', 'BLOCK_RECORD') for j in range(max(0, i - 12), i)))
    j = ms
    while pairs[j][0] != '5':
        j -= 1
    ms_handle = pairs[j][1].strip()

    ce = find(pairs, lambda i, p: p == ('0', 'ENDSEC'), find(pairs, lambda i, p: p == ('2', 'CLASSES')))
    classes = []
    for dxf, cpp, is_ent in (('POINTCLOUDDEFEX', 'AcDbPointCloudDefEx', 0), ('POINTCLOUDEX', 'AcDbPointCloudEx', 1)):
        classes += [('0', 'CLASS'), ('1', dxf), ('2', cpp), ('3', 'AcDbPointCloudObj'), ('90', '1153'),
                    ('91', '1'), ('280', '0'), ('281', str(is_ent))]
    pairs[ce:ce] = classes

    es = find(pairs, lambda i, p: p == ('2', 'ENTITIES'))
    ee = find(pairs, lambda i, p: p == ('0', 'ENDSEC'), es)
    # The oracle cloud: placed at (16,12,0) with unit axes, extents (0,0,0)-(4,3,2) in its own frame.
    entity = [('0', 'POINTCLOUDEX'), ('5', '%X' % h_ent), ('330', ms_handle), ('100', 'AcDbEntity'), ('8', '0'),
              ('100', 'AcDbPointCloudEx'), ('70', '1'),
              ('10', '0.0'), ('20', '0.0'), ('30', '0.0'), ('11', '4.0'), ('21', '3.0'), ('31', '2.0'),
              ('12', '16.0'), ('22', '12.0'), ('32', '0.0'),
              ('210', '1.0'), ('220', '0.0'), ('230', '0.0'), ('211', '0.0'), ('221', '1.0'), ('231', '0.0'),
              ('212', '0.0'), ('222', '0.0'), ('232', '1.0'),
              ('290', '0'), ('330', '%X' % h_def), ('1', 'ORACLE'), ('291', '0'), ('71', '0'),
              ('1', ''), ('1', ''), ('1', ''), ('40', '0.0'), ('41', '0.0'), ('90', '0'), ('91', '0'),
              ('71', '0'), ('72', '0'), ('292', '0'), ('293', '0'), ('294', '0'), ('295', '0'), ('92', '0'),
              ('93', '0'), ('93', '0')]
    pairs[ee:ee] = entity

    os_ = find(pairs, lambda i, p: p == ('2', 'OBJECTS'))
    rd = find(pairs, lambda i, p: p == ('0', 'DICTIONARY'), os_)
    k = rd + 1
    while pairs[k][0] != '5':
        k += 1
    root = pairs[k][1].strip()
    k = find(pairs, lambda i, p: p == ('100', 'AcDbDictionary'), rd) + 1
    while pairs[k][0] in ('280', '281'):
        k += 1
    pairs[k:k] = [('3', 'ACAD_POINTCLOUD_EX_DICT'), ('350', '%X' % h_dict)]
    oe = find(pairs, lambda i, p: p == ('0', 'ENDSEC'), os_)
    pairs[oe:oe] = [
        ('0', 'DICTIONARY'), ('5', '%X' % h_dict), ('102', '{ACAD_REACTORS'), ('330', root), ('102', '}'),
        ('330', root), ('100', 'AcDbDictionary'), ('281', '1'), ('3', 'ORACLE'), ('350', '%X' % h_def),
        ('0', 'POINTCLOUDDEFEX'), ('5', '%X' % h_def), ('102', '{ACAD_REACTORS'), ('330', '%X' % h_dict),
        ('330', '%X' % h_ent), ('102', '}'), ('330', '%X' % h_dict), ('100', 'AcDbPointCloudDefEx'), ('90', '1'),
        ('1', 'C:/nowhere/oracle.rcs'), ('280', '0'), ('160', '0'),
        ('10', '0.0'), ('20', '0.0'), ('30', '0.0'), ('11', '4.0'), ('21', '3.0'), ('31', '2.0')]
    with open(out, 'wb') as f:
        f.write(('\r\n'.join('%s\r\n%s' % (c.rjust(3), v) for c, v in pairs) + '\r\n').encode('utf-8'))


def read(folder, cases):
    for k in cases:
        path = os.path.join(folder, 'case-%s.dxf' % k)
        if not os.path.exists(path):
            print('### pointcloud-%s no-dxf' % k)
            continue
        pairs = [(c, v.strip()) for c, v in load_pairs(path)]
        clouds = []
        for i, (c, v) in enumerate(pairs):
            if c == '0' and v.upper() in ('ACDBPOINTCLOUDEX', 'POINTCLOUDEX'):
                g, j = {}, i + 1
                while pairs[j][0] != '0':
                    g.setdefault(pairs[j][0], pairs[j][1])
                    j += 1
                v3 = lambda a, b, c_: '(%s %s %s)' % (g.get(a), g.get(b), g.get(c_))
                clouds.append('(12 %s) (210 %s) (211 %s) (212 %s)' % (
                    v3('12', '22', '32')[1:-1], v3('210', '220', '230')[1:-1], v3('211', '221', '231')[1:-1],
                    v3('212', '222', '232')[1:-1]))
        print('### pointcloud-%s count=%d %s' % (k, len(clouds), ' | '.join(clouds)))


if __name__ == '__main__':
    if sys.argv[1] == 'splice':
        splice(sys.argv[2], sys.argv[3])
    else:
        read(sys.argv[2], sys.argv[3:])
