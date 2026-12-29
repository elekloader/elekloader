# SPDX-License-Identifier: GPL-2.0-or-later
"""The Drive Loader's +Drive storage allocator (mods/drive-loader-ar2/dstore.c), built for the computer
and run through every step of js/test/drivestore-vectors.json: the same placements, table entries,
layout IDs, room refusals and /mods/.store bytes as elekloader/drive_store.py. With --a4, the Analog
Four MKII's (mods/drive-loader-a4mk2/dstore.c: lock codes per track kind) through
js/test/drivestore-a4-vectors.json (tests/test_drive_a4_dstore_host.py runs that).

    python tests/test_drive_store_host.py [--a4]

Needs a C compiler (cc). The notes drive_store.py writes for a person are not compared: the loader
does not make them."""
import json
import os
import re
import subprocess
import sys
import tempfile

HERE = os.path.dirname(os.path.abspath(__file__))
ROOT = os.path.dirname(HERE)
SRC = os.path.join(ROOT, 'mods', 'drive-loader-ar2')
VECTORS = os.path.join(ROOT, 'js', 'test', 'drivestore-vectors.json')
A4_SRC = os.path.join(ROOT, 'mods', 'drive-loader-a4mk2')
A4_VECTORS = os.path.join(ROOT, 'js', 'test', 'drivestore-a4-vectors.json')
SCOPES = ('sound', 'kit', 'global', 'track', 'pattern', 'project')
TABLES = ('core_lock_codes', 'core_lock_ccs', 'core_field_inits', 'core_handles')
FLAGS = (('lock', 1), ('cc', 2), ('lfo', 4), ('mod', 16), ('handle', 32))


def build(work, src=SRC):
    exe = os.path.join(work, 'drive_store_host')
    subprocess.run(['cc', '-O1', '-Wall', '-DDL_HOST', '-I' + src, '-o', exe, os.path.join(HERE, 'drive_store_host.c'),
                    os.path.join(src, 'dstore.c'), os.path.join(src, 'sha256.c'), os.path.join(src, 'dlink.c'),
                    os.path.join(src, 'json.c')], check=True)
    return exe


XSCOPES = tuple('x' + s for s in SCOPES)
WHERE = {True: 1, False: 2}                     # "inline": true, false; else "prefer" (0)
CSCOPES = ('cproject', 'cglobal')               # core-ar2 0.29
KEYS = ('scene', 'perf', 'sample', 'step')      # drive_store.KEYS
KEY_NUM = {k: i + 1 for i, k in enumerate(KEYS)}


def caps(src):
    """What the loader in src keeps, from its dstore.h: 'ext' extension storage (DS_ALL), 'cold' cold blobs
    (DS_CPROJECT, core-ar2 0.29), 'keyed' keyed fields (DS_MAX_KEYED), 'lay' the layout record (DS_MAX_LISTED). The harness sends only the words that
    loader reads."""
    with open(os.path.join(src, 'dstore.h'), encoding='utf-8') as fh:
        h = fh.read()
    m = re.search(r'DS_COLD = (\d+)', h)          # its flag: 64 on the Rytm, 128 on the A4 (whose 64 is DS_CV)
    return {'lay': '#define DS_MAX_LISTED ' in h, 'pins': '#define DS_PINS ' in h, 'ext': '#define DS_ALL ' in h, 'cold': '#define DS_CPROJECT ' in h, 'keyed': '#define DS_MAX_KEYED ' in h,
            'cold_flag': int(m.group(1)) if m else 0}


def want_words(mods, cap, requests=()):
    """The chosen mods' fields as the loader gives them: by mod id (bytes), each mod's in its order; with
    extension storage each one's "inline", count and bytes, and with keyed fields its key (dlink.c expands a
    keyed field into its array). An "on_request" field nothing asks for is not given (dlink.c wanted())."""
    sys.path.insert(0, ROOT)
    from elekloader import drive_store as ds, store
    kept = {(d[0], d[1]) for d in ds.Want(mods, [tuple(r) for r in requests]).decls}
    out = []
    for m in sorted(mods, key=lambda m: m['id'].encode('utf-8')):
        m, smp = store.expand_samples(m)
        keys = dict.fromkeys(smp, 'sample')
        m, sc = store.expand_scenes(m)
        keys.update(sc)
        for f in m['storage']:
            if (m['id'], f['sym']) not in kept:
                continue
            flags = sum(v for k, v in FLAGS if f.get(k) is True) | (8 if f.get('smooth') is False else 0) \
                | (64 if f.get('track') == 'cv' else 0) | (cap['cold_flag'] if f.get('cold') is True else 0)
            w = '%s %s %d %d %d %d' % (m['id'].encode('utf-8').hex(), f['sym'].encode('utf-8').hex(),
                                       SCOPES.index(f['scope']) + 1, f.get('bits', 8), f.get('init', 0), flags)
            if cap['ext']:
                w += ' %d %d %d' % (WHERE.get(f.get('inline'), 0), f.get('count', 0), f.get('bytes', 0))
            if cap['keyed']:
                w += ' %d' % KEY_NUM.get(keys.get(f['sym']), 0)
            if cap['pins']:
                w += ' %s' % f.get('offset', '-')
            out.append(w)
    return out


def layout_words(lay):
    """The base's layout record: its fields and its freed lock codes (an empty name as one zero byte)."""
    if lay is None:
        return ['0']
    alls, kinds = SCOPES + XSCOPES + CSCOPES, ('synth', 'fx', 'cv')
    name = lambda t: t.encode('utf-8').hex() or '00'  # noqa: E731
    out = ['1', str(len(lay['fields']))]
    for f in lay['fields']:
        kind = 3 if f['scope'] in CSCOPES else 2 if 'bytes' in f else 1 if 'count' in f else 0
        out += [str(alls.index(f['scope']) + 1), str(int(f['freed'])), str(f['offset']), str(f['bits']), str(f.get('init', 0)),
                str(kind), str(f.get('bytes', f.get('count', 0))), name(f['mod']), name(f['sym'])]
    out.append(str(len(lay['codes'])))
    for c in lay['codes']:
        out += [str(c['code']), str(kinds.index(c['kind']) if 'kind' in c else 0), name(c['mod']), name(c['sym'])]
    return out


def list_places(rnd, bj, st):
    """A build that takes a layout's places into its record (drive_store.carry): st's fields and codes become freed ones
    it lists, some forgotten since (their bits stay taken, with no name), some in the build again (not freed). The
    scopes' used marks go past them."""
    lay = bj['layout']
    end_of = lambda f: f['offset'] + (8 * f['bytes'] if 'bytes' in f else f['bits'] * f.get('count', 1))  # noqa: E731
    for f in st['parked'] + st['fields']:
        if any(g['scope'] == f['scope'] and g['offset'] < end_of(f) and f['offset'] < end_of(g) for g in lay['fields']):
            continue                            # there already, or on bits the build has given out since
        g = dict({k: f[k] for k in ('mod', 'sym', 'scope', 'offset', 'bits', 'init', 'count', 'bytes') if k in f}, freed=True)
        x = rnd.random()
        if x < 0.1:
            g = {'mod': '', 'sym': '', 'scope': f['scope'], 'offset': f['offset'], 'bits': f['bits'], 'freed': True,
                 **({'bytes': f['bytes']} if 'bytes' in f else {'count': f['count']} if 'count' in f else {})}
        elif x < 0.2:
            g['freed'] = False
        lay['fields'].append(g)
        end = end_of(f)
        if f['scope'] in SCOPES:
            bj['scopes'][f['scope']][1] = max(bj['scopes'][f['scope']][1], end)
        else:
            u = bj['ext' if f['scope'] in XSCOPES else 'cold']['used']
            u[f['scope']] = max(u[f['scope']], end)
    codes = {(c.get('kind'), c['code']): c for c in lay['codes'] + st['freed_codes'] + st['codes']}
    taken = {b[1] & 0xFF for b in bj['codes']}
    lay['codes'] = [{k: c[k] for k in ('kind', 'code', 'mod', 'sym') if k in c} for c in codes.values() if c['code'] not in taken]


def step_input(bj, mods, prev, op, arg, cap):
    words = []
    for s in SCOPES:
        words += [str(x) for x in bj['scopes'][s]]
    words += [str(bj['flashed_id']), str(len(bj['ancestors']))] + [str(a) for a in bj['ancestors']]
    words += [str(len(bj['codes']))] + [str(x) for c in bj['codes'] for x in c]
    words += [str(len(bj['ccs']))] + [str(x) for c in bj['ccs'] for x in c]
    words += [str(bj['inits'])] + [str(-1 if bj['room'].get(t) is None else bj['room'][t]) for t in TABLES]
    words += [str(int(bj.get('live_dst', False)))]
    if cap['ext']:
        x = bj.get('ext')
        words.append('1' if x else '0')
        if x:
            for xs in XSCOPES:
                words += [str(x['used'][xs]), str(x['gen'][xs])]
            words += [str(x['sectors']), str(bj.get('nfields', 0)), str(bj['room'].get('core_ext_fields', -1))]
            if cap['cold']:
                c = bj.get('cold')
                words.append('1' if c else '0')
                if c:
                    for cs in CSCOPES:
                        words += [str(c['used'][cs]), str(c['gen'][cs])]
            if cap['keyed']:
                fk = bj.get('flashed_keys') or {}
                words += [str(sum(1 << KEY_NUM[k] for k in bj.get('keeps', ())))]
                words += [str(fk.get(k, 0)) for k in KEYS]
    if cap['lay']:
        words += layout_words(bj.get('layout'))
    w = want_words(mods, cap, bj.get('requests', ()))
    words += [str(len(w))] + w
    words += [prev.hex() if prev else '-', op]
    if op == 'forget':
        words.append(arg.encode('utf-8').hex())
    return ' '.join(words) + '\n'


def random_runs(exe, runs, steps, cap, seed=5, a4=False):
    import random
    sys.path.insert(0, ROOT)
    from elekloader import drive_store as ds
    from elekloader.elemod import ModError
    # of the builds: how many took the +Drive's places and generations, and how many then had none to repack
    ntook = nstay = nfirst = 0
    rnd, fails, nx, nk, nc, npin, nref, nh, nl = random.Random(seed), [], 0, 0, 0, 0, 0, 0, 0
    room = {'sound': 56, 'kit': 64, 'global': 40, 'track': 16, 'pattern': 32, 'project': 3776}
    if a4:
        room = {'sound': 32, 'kit': 128, 'global': 64, 'track': 16, 'pattern': 32, 'project': 18224}
    names = ['a', 'b', 'duck', 'fx-sends', 'lfo-rnd', 'voice-dac', '\u00e9cho', 'zed', 'z2']

    def pin(f, r):
        """Sometimes an "offset" (a loader that places them): in the item's bits, in its record, on another's."""
        if f["scope"] not in room or r.random() >= 0.15:
            return f
        if 'bytes' in f:
            f['offset'] = 8 * r.choice([0, 3, 100, 600, 5000, 2000000])
        elif 'count' in f or f.get('inline') is False:
            f['offset'] = r.choice([0, 8, 64, 4000, 4030, 4032, 12096, 70000])
        else:
            f['offset'] = r.choice([0, 4, 8, 12, 20, 30, room[f['scope']] - f['bits'], room[f['scope']] - 8, 5000])
        return f

    def mod(i, ver, ext=False, keyed=False, cold=False):
        m = mod_(i, ver, ext, keyed, cold)
        if cap['pins']:
            r = random.Random(i * 7919 + ver)
            m['storage'] = [pin(f, r) for f in m['storage']]
        return m

    def mod_(i, ver, ext=False, keyed=False, cold=False):
        r = random.Random(i * 1000 + ver)
        fields = []
        for k in range(r.randint(1, 3)):
            if ext and r.random() < 0.15:         # core-ar2 0.28: a byte blob, sometimes past a sector
                f = {'sym': 's%s_%d' % (names[i].encode('utf-8').hex(), k),
                     'scope': r.choice(['sound', 'kit', 'project', 'pattern', 'global']),
                     'bytes': r.choice([1, 7, 500, 1200, 40000])}
                if cold and f['scope'] in ('project', 'global') and r.random() < 0.5:
                    f['cold'] = True              # core-ar2 0.29: a cold blob
                    if f['scope'] == 'global' and r.random() < 0.3:
                        f['bytes'] = 20000        # past a global slot's part with another
                fields.append(f)
                continue
            if keyed and r.random() < 0.2:          # a perf- or step-scope field (core-a4mk2 0.14)
                fields.append({'sym': 's%s_%d' % (names[i].encode('utf-8').hex(), k),
                               'scope': r.choice(['perf', 'step', 'step']), 'bits': r.choice([1, 3, 8]),
                               'init': r.randrange(2)})
                continue
            scope = r.choice(['sound', 'sound', 'kit', 'global', 'project', 'track'])
            bits = r.choice([1, 2, 3, 4, 7, 8, 16, 28])
            f = {'sym': 's%s_%d' % (names[i].encode('utf-8').hex(), k), 'scope': scope, 'bits': bits}
            if scope in ('sound', 'kit') and r.random() < 0.6:
                f['lock'] = True
                if r.random() < 0.5:
                    f['cc'] = True
                if r.random() < 0.3 and not a4:
                    f['lfo'] = True
                if r.random() < 0.2:
                    f['smooth'] = False
                if (scope == 'sound' or a4) and r.random() < 0.2:
                    f['mod'] = True
                if a4 and scope == 'kit' and r.random() < 0.4:
                    f['track'] = 'cv'          # the CV track's
            elif r.random() < 0.2:
                f['handle'] = True
            if not f.get('handle') and r.random() < 0.25:
                f['init'] = r.randrange(1, 1 << bits)
            if ext and r.random() < 0.4:            # "inline" true or false; or an array
                c = r.random()
                if c < 0.3 and not f.get('lock') and not f.get('handle'):
                    f['count'] = r.choice([2, 40, 300, 2000])
                else:
                    f['inline'] = c < 0.6
            fields.append(f)
        return {'id': names[i], 'storage': fields}
    for run in range(runs):
        st, prev = None, None
        used = {s: 0 for s in room}
        gen = {s: 1 for s in room}
        if a4:                                  # each kind's flashed codes: synth (sound), FX and CV (kit)
            codes = []
            for i, (d, fl) in enumerate(((1 << 28, 0), (2 << 28, 0), (2 << 28, 0x800))):
                codes += [(d | i << 16, c | fl) for c in sorted(rnd.sample(range(0x70, 0x80), rnd.choice([0, 2, 14, 16])))]
            ccs = [(0, c) for c in rnd.sample([12, 31, 47, 63, 96, 100, 101], rnd.choice([0, 1, 3]))]
        else:
            codes = [(1 << 28, c) for c in sorted(rnd.sample(range(42, 128), rnd.choice([0, 2, 20, 80])))]
            if codes and rnd.random() < 0.5:
                codes[0] = (1 << 28 | 3 << 22, codes[0][1] | 0x100)
            ccs = [(0, c) for c in rnd.sample([8, 9, 48, 84, 85, 119, 116], rnd.choice([0, 1, 3]))]
        vers = [0] * len(names)
        live = run % 2 == 1 and not a4          # odd runs: a core with its LFO fields live (core_lfo_dsts)
        ext = run % 4 >= 2 and cap['ext']       # runs 3, 4 of each 4: extension storage (core-ar2 0.28)
        keyed = ext and cap['keyed']            # and with it keyed fields (core-a4mk2 0.14, core-ar2 0.30)
        xused = {xs: 0 for xs in XSCOPES}
        xgen = {xs: 1 for xs in XSCOPES}
        cold = ext and cap['cold'] and run % 8 >= 4   # and of those, half with cold storage (core-ar2 0.29)
        cused = {cs: 0 for cs in CSCOPES}
        cgen = {cs: 1 for cs in CSCOPES}
        lay = {'fields': [], 'codes': []} if cap['lay'] and run % 16 >= 8 else None   # the layout record
        turn = random.Random(seed * 1000 + run)
        fid, anc = 0x5a17c0de + run, [0x1234]
        if ext and run % 4 == 3:                # a build with no extension or cold field of its own yet
            xgen, cgen = {xs: 0 for xs in XSCOPES}, {cs: 0 for cs in CSCOPES}
        for k in range(steps):
            if rnd.random() < 0.15:
                s = rnd.choice(list(room))
                was, used[s] = used[s], min(room[s], used[s] + rnd.choice([4, 16]))
                if lay is not None and used[s] > was:
                    lay['fields'].append({'mod': 'core', 'sym': 'c%d' % k, 'scope': s, 'offset': was,
                                          'bits': used[s] - was, 'freed': rnd.random() < 0.3})
            if rnd.random() < 0.08:
                gen[rnd.choice(list(room))] += 1
            if rnd.random() < 0.1:
                vers[rnd.randrange(len(names))] += 1
            if ext and rnd.random() < 0.15:
                xused[rnd.choice(XSCOPES)] += rnd.choice([8, 100])
            if ext and rnd.random() < 0.08:
                xgen[rnd.choice(XSCOPES)] += 1
            if cold and rnd.random() < 0.15:
                cused[rnd.choice(CSCOPES)] += rnd.choice([8, 800, 100000])
            if cold and rnd.random() < 0.08:
                cgen[rnd.choice(CSCOPES)] += 1
            for g, u in ((xgen, xused), (cgen, cused)):     # its first: generation 1 for them all
                if ext and not any(g.values()) and (any(u.values()) or turn.random() < 0.3):
                    g.update({s: 1 for s in g})
                    u[turn.choice(list(u))] += 8
                    nfirst += st is not None
            if st is not None and turn.random() < 0.15:     # a .store with a full list of earlier layouts
                st['ids'] = (st['ids'] + [0x7e570000 + i for i in range(15)])[:15]
                prev = ds.encode(st)
            took = st is not None and turn.random() < 0.25
            if took:                            # a build given the .store: its generations and IDs
                now = {s: sc['gen'] for s, sc in st['scopes'].items()}
                for g in (gen, xgen, cgen):
                    g.update({s: now[s] for s in g if s in now})
                anc = list(dict.fromkeys([st['id']] + st['ids'] + [fid] + anc))[:15]
                fid += 0x01000000
                ntook += 1
            spare = rnd.choice([32, 32, 32, 2])
            bj = {'device': 'analog-four-mk2' if a4 else 'analog-rytm-mk2', 'scopes': {s: [room[s], used[s], gen[s]] for s in room},
                  'flashed_id': fid, 'ancestors': anc, 'codes': [list(c) for c in codes],
                  'ccs': [list(c) for c in ccs], 'inits': rnd.choice([0, 3]), 'room': {t: spare for t in TABLES},
                  'live_dst': live}
            if ext:
                bj['ext'] = {'used': dict(xused), 'gen': dict(xgen), 'ram': 0, 'bytes': 0,
                             'sectors': rnd.choice([4096, 4096, 300 if lay is None else 4096])}
                bj['nfields'] = rnd.choice([0, 3])
                bj['room']['core_ext_fields'] = rnd.choice([64, 64, 2])
            if keyed:                           # a core that keeps both keys, or perf only; its flashed entries'
                bj['keeps'] = rnd.choice([['perf', 'step'], ['perf', 'step'], ['perf']])
                bj['flashed_keys'] = rnd.choice([{}, {}, {'perf': 31, 'step': 1}])
            if cold:
                bj['cold'] = {'used': dict(cused), 'gen': dict(cgen)}
            if lay is not None:
                bj['layout'] = lay
                if st is not None and rnd.random() < 0.3:      # the build is given the .store
                    list_places(rnd, bj, st)
                    used = {s: bj['scopes'][s][1] for s in room}
                    xused = dict(bj['ext']['used']) if ext else xused
                    cused = dict(bj['cold']['used']) if cold else cused
                    if rnd.random() < 0.5:                     # and the unit's file is gone
                        st, prev = None, None
            mods = [mod(i, vers[i], ext, keyed, cold) for i in sorted(rnd.sample(range(len(names)), rnd.randint(0, 5)))]
            b = ds.Base(bj['device'], bj['scopes'], bj['flashed_id'], bj['ancestors'], bj['codes'], bj['ccs'],
                        bj['inits'], bj['room'], live_dst=live, ext=bj.get('ext'), nfields=bj.get('nfields', 0),
                        keeps=bj.get('keeps', ()), flashed_keys=bj.get('flashed_keys'), cold=bj.get('cold'),
                        layout=bj.get('layout'))
            name = 'random run %d step %d' % (run + 1, k + 1)
            if rnd.random() < 0.1 and st is not None and st['parked']:
                who = rnd.choice(st['parked'])['mod']
                st, changed = ds.forget(st, who)
                exp = {'changed': changed, 'store': ds.encode(st).hex()}
                r = subprocess.run([exe], input=step_input(bj, [], prev, 'forget', who, cap), capture_output=True, text=True)
                prev = ds.encode(st)
                if r.returncode or json.loads(r.stdout) != exp:
                    fails.append(name + ' (forget)')
                continue
            w = ds.Want(mods)
            short = ds.fit(b, w)
            r = subprocess.run([exe], input=step_input(bj, mods, prev, 'fit', [], cap), capture_output=True, text=True)
            if r.returncode or json.loads(r.stdout)['fit'] != [list(x) for x in short]:
                fails.append(name + ' (fit)')
                continue
            refused = {x[0] for x in short}
            nref += sum(1 for x in short if x[1] == 'offset')
            mods = [m for m in mods if m['id'] not in refused]
            try:
                p = ds.allocate(b, st, ds.Want(mods))
            except ModError:
                continue
            r = subprocess.run([exe], input=step_input(bj, mods, prev, 'place', [], cap), capture_output=True, text=True)
            got = json.loads(r.stdout) if not r.returncode else {}
            sm = p.summary()
            exp = {'id': sm['id'], 'ancestors': sm['ancestors'],
                   'gens': [sm['generations'][s] for s in SCOPES + XSCOPES + CSCOPES if s in sm['generations']],
                   'fields': sm['fields'], 'parked': sm['parked'], 'codes': sm['codes'], 'ccs': sm['ccs'],
                   'inits': sm['inits'], 'handles': sm['handles'], 'lfo_dsts': sm['lfo_dsts'], 'store': sm['store']}
            nstay += took and st is not None and any(sc['fgen'] != sc['gen'] for sc in st['scopes'].values()) \
                and all(p.generations[s] == sc['gen'] for s, sc in st['scopes'].items() if s in p.generations)
            npin += any('offset' in f for m in mods for f in m['storage'])
            nl += lay is not None and bool(lay['fields'])
            nh += sum(1 for f in p.state['fields'] if f.get('home'))
            if 'ext_layout' in sm:
                nx += any('x' in st_f['scope'] for st_f in p.state['fields'])
                nk += any(st_f.get('key') for st_f in p.state['fields'])
                nc += any(st_f['scope'] in CSCOPES for st_f in p.state['fields'])
                exp.update(ext_layout=sm['ext_layout'], ext_ram=sm['ext_ram'], ext_fields=sm['ext_fields'])
            if 'cold_layout' in sm:
                exp['cold_layout'] = sm['cold_layout']
            got.pop('nparked', None)
            if got != exp:
                fails.append(name)
                if os.environ.get('DS_DUMP'):       # the step's input and drive_store's state, to replay it
                    with open(os.path.join(os.environ['DS_DUMP'], name.replace(' ', '_') + '.txt'), 'w') as fh:
                        fh.write(step_input(bj, mods, prev, 'place', [], cap))
                        fh.write(json.dumps({'prev': ds.decode(prev) if prev else None, 'mods': mods, 'bj': bj,
                                             'notes': sm['notes']}, indent=1))
                for key in exp:
                    if got.get(key) != exp[key]:
                        print('  %s %s: got %s want %s' % (name, key, got.get(key), exp[key]))
            st, prev = ds.decode(p.bytes), p.bytes
    print('%s %d random runs of %d steps (%d placements with extension fields, %d with keyed ones, %d with cold blobs, '
          '%d with an "offset", %d refused for one, %d on builds that list places, %d fields on one kept)'
          % ('ok  ' if not fails else 'FAIL', runs, steps, nx, nk, nc, npin, nref, nl, nh))
    print('     %d builds with a .store\'s generations, %d of a repacked one\'s that kept them, %d with their first extension '
          'or cold fields' % (ntook, nstay, nfirst))
    if not nstay or not nfirst:
        fails.append('random runs: no build took a repacked .store over, or none had its first extension fields')
    if cap['lay'] and not nh:
        fails.append('random runs: no field took a kept place back')
    return fails


def main(a4=False):
    work = tempfile.mkdtemp()
    src = A4_SRC if a4 else SRC
    exe, cap = build(work, src), caps(src)
    data = json.load(open(A4_VECTORS if a4 else VECTORS, encoding='utf-8'))
    M = data['mods']
    fails, n = [], 0
    for run in data['runs']:
        prev = None
        if not cap['ext'] and any(bj.get('ext') for bj, _s in run['steps']):
            print('skip %s: the loader keeps no extension storage' % run['name'])
            continue
        for i, ((bj, (op, arg)), want) in enumerate(zip(run['steps'], run['results'])):
            mods = [M[k] for k in arg] if op in ('place', 'fit') else []
            r = subprocess.run([exe], input=step_input(bj, mods, prev, op, arg, cap), capture_output=True, text=True)
            name = '%s, step %d (%s)' % (run['name'], i + 1, op)
            n += 1
            if r.returncode:
                fails.append('%s: exit %d %s' % (name, r.returncode, r.stderr))
                continue
            got = json.loads(r.stdout)
            if op == 'fit':
                ok = got['fit'] == want['fit']
            elif op == 'forget':
                ok = got == {'changed': want['changed'], 'store': want['store']}
                prev = bytes.fromhex(want['store'])
            elif 'error' in want:
                ok = 'error' in got
            else:
                exp = {'id': want['id'], 'ancestors': want['ancestors'],
                       'gens': [want['generations'][s] for s in SCOPES + XSCOPES + CSCOPES if s in want['generations']],
                       'fields': want['fields'],
                       'parked': want['parked'], 'codes': want['codes'], 'ccs': want['ccs'],
                       'inits': want['inits'], 'handles': want['handles'], 'lfo_dsts': want.get('lfo_dsts', {}),
                       'store': want['store']}
                if 'ext_layout' in want:
                    exp.update(ext_layout=want['ext_layout'], ext_ram=want['ext_ram'], ext_fields=want['ext_fields'])
                if 'cold_layout' in want:
                    exp['cold_layout'] = want['cold_layout']
                got.pop('nparked', None)
                ok = got == exp
                if not ok:
                    for k in exp:
                        if got.get(k) != exp[k]:
                            print('  %s: got %s\n  %s  want %s' % (k, got.get(k), ' ' * len(k), exp[k]))
                prev = bytes.fromhex(want['store'])
            print('%s %s' % ('ok  ' if ok else 'FAIL', name))
            if not ok:
                fails.append(name)
    # random runs against drive_store.py itself: sets coming and going on builds that change under them
    fails += random_runs(exe, 80, 8, cap, a4=a4)
    n += 80 * 8
    # a .store the loader does not take reads as a fresh placement
    bad = step_input(data['runs'][0]['steps'][0][0], [], b'DLST' + bytes(60), 'place', [], cap)
    r = subprocess.run([exe], input=bad, capture_output=True, text=True)
    ok = not r.returncode and json.loads(r.stdout)['store'] == data['runs'][0]['results'][0]['store']
    print('%s a bad .store reads as none' % ('ok  ' if ok else 'FAIL'))
    if not ok:
        fails.append('bad store')
    # pool ids (the header's flags bit 0) ride on the knob runs' formats, extension and cold ones too: the
    # loader keeps a previous .store's ids whole (ds_pools_in 0) and writes them after the runs
    from elekloader import drive_store as ds
    far = (ds.FORMAT_EXT, ds.FORMAT_COLD, ds.FORMAT_EXT_KINDS, ds.FORMAT_COLD_KINDS)
    pooled = {'pool_ids': [{'pool': 'smpl_machines', 'mod': 'temposlice', 'index': 0, 'id': 29}],
              'freed_pool_ids': [{'pool': 'smpl_machines', 'mod': 'a-gone-mod', 'index': 0, 'id': 28}]}
    seen = set()
    for run in data['runs']:
        prev = None
        if not cap['ext'] and any(bj.get('ext') for bj, _s in run['steps']):
            continue
        for (bj, (op, arg)), want in zip(run['steps'], run['results']):
            fmt = int.from_bytes(prev[4:6], 'big') if prev else None
            if op == 'place' and 'store' in want and fmt in far + (ds.FORMAT_ONE_KNOBS, ds.FORMAT_KNOBS) \
                    and fmt not in seen:
                seen.add(fmt)
                p_in = ds.encode(dict(ds.decode(prev), **pooled))
                r = subprocess.run([exe], input=step_input(bj, [M[k] for k in arg], p_in, op, arg, cap),
                                   capture_output=True, text=True)
                exp = ds.encode(dict(ds.decode(bytes.fromhex(want['store'])), **pooled))
                ok = not r.returncode and bytes.fromhex(json.loads(r.stdout)['store']) == exp
                print('%s pool ids kept over format %d' % ('ok  ' if ok else 'FAIL', fmt))
                n += 1
                if not ok:
                    fails.append('pool ids, format %d' % fmt)
            if op == 'fit':
                continue
            prev = bytes.fromhex(want['store']) if 'store' in want else prev
    if not seen & set(far) and cap['ext']:
        fails.append('pool ids: no extension or cold step in the vectors')
    # machine slots (flags bit 1, the Rytm's): kept the same way, after the pool ids
    machined = {'machines': [{'mod': 'xrtest', 'index': 0, 'slot': 45, 'knobs': 1}],
                'freed_machines': [{'mod': 'a-gone-mod', 'index': 1, 'slot': 48, 'knobs': 4}]}
    seen = set()
    for run in data['runs'] if not a4 else ():
        prev = None
        if not cap['ext'] and any(bj.get('ext') for bj, _s in run['steps']):
            continue
        for (bj, (op, arg)), want in zip(run['steps'], run['results']):
            fmt = int.from_bytes(prev[4:6], 'big') if prev else None
            if op == 'place' and 'store' in want and fmt in far + (ds.FORMAT_ONE_KNOBS,) and fmt not in seen:
                seen.add(fmt)
                for extra in (machined, dict(pooled, **machined)):
                    p_in = ds.encode(dict(ds.decode(prev), **extra))
                    r = subprocess.run([exe], input=step_input(bj, [M[k] for k in arg], p_in, op, arg, cap),
                                       capture_output=True, text=True)
                    exp = ds.encode(dict(ds.decode(bytes.fromhex(want['store'])), **extra))
                    ok = not r.returncode and bytes.fromhex(json.loads(r.stdout)['store']) == exp
                    what = 'machine slots%s kept over format %d' % (' and pool ids' if 'pool_ids' in extra else '', fmt)
                    print('%s %s' % ('ok  ' if ok else 'FAIL', what))
                    n += 1
                    if not ok:
                        fails.append(what)
            if op == 'fit':
                continue
            prev = bytes.fromhex(want['store']) if 'store' in want else prev
    if not a4 and not seen:
        fails.append('machine slots: no step in the vectors')
    if fails:
        print('%d of %d failed' % (len(fails), n + 1))
        return 1
    print('all %d passed' % (n + 1))
    return 0


if __name__ == '__main__':
    sys.exit(main(a4='--a4' in sys.argv[1:]))
