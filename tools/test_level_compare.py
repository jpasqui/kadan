"""Host checks of level_compare.py on small cooked levels this test writes itself. No game files."""
import io
import json
from pathlib import Path
import struct
import sys
import tempfile
import unittest
from contextlib import redirect_stdout

HERE = Path(__file__).resolve().parent
sys.path.insert(0, str(HERE))
import level_compare as lc


def i32(v):
    return struct.pack('<i', v)


def u32(v):
    return struct.pack('<I', v)


def f32(*values):
    return struct.pack(f'<{len(values)}f', *values)


def fstring(text):
    if not text:
        return i32(0)
    raw = text.encode() + b'\0'
    return i32(len(raw)) + raw


def guid(n):
    return struct.pack('<4I', n, n + 1, n + 2, n + 3)


GUID_TEXT = lambda n: lc.guid_text(guid(n))


class PackageWriter:
    """A legacy cooked package: names, imports, exports and the export bodies, laid out as UE 4.26 cooks them."""

    def __init__(self):
        self.names = ['None']
        self.imports = []
        self.exports = []

    def name(self, text):
        base, number = text, 0
        if text not in self.names:
            self.names.append(text)
        return i32(self.names.index(base)) + i32(number)

    def import_(self, class_package, class_name, outer, name):
        self.imports.append((class_package, class_name, outer, name))
        return -len(self.imports)

    def script_class(self, package, name):
        """An import of a class in a script package, and its default object."""
        top = next((-i - 1 for i, item in enumerate(self.imports) if item[3] == package and item[2] == 0), None)
        if top is None:
            top = self.import_('/Script/CoreUObject', 'Package', 0, package)
        cls = self.import_('/Script/CoreUObject', 'Class', top, name)
        default = self.import_(package, name, top, 'Default__' + name)
        return cls, default

    def export(self, cls, outer, name, template=0, flags=0):
        self.exports.append({'class': cls, 'outer': outer, 'name': name, 'template': template, 'flags': flags,
                             'body': b''})
        return len(self.exports)

    def set_body(self, index, body):
        self.exports[index - 1]['body'] = body

    # Tagged properties ------------------------------------------------------------------------------------------

    def tag(self, name, kind, payload, details=(), bool_value=None, struct_name=None, index=0):
        out = self.name(name) + self.name(kind) + i32(len(payload)) + i32(index)
        if kind == 'StructProperty':
            out += self.name(struct_name) + b'\0' * 16
        for detail in details:
            out += self.name(detail)
        if kind == 'BoolProperty':
            out += bytes([1 if bool_value else 0])
        return out + b'\0' + payload

    def end(self):
        return self.name('None')

    # Writing ----------------------------------------------------------------------------------------------------

    def write(self, path, bulk_start=0):
        body = b''.join(item['body'] for item in self.exports)
        imports = b''.join(self.name(cp) + self.name(cn) + i32(outer) + self.name(n)
                           for cp, cn, outer, n in self.imports)
        for item in self.exports:
            self.name(item['name'])
        # Every name is in the list now, so the table can be written.
        names = b''.join(fstring(n) + b'\0\0\0\0' for n in self.names)

        def summary(header_size, names_at, imports_at, exports_at):
            out = u32(lc.MAGIC) + i32(-7) + i32(0) + i32(0) + i32(0) + i32(0) + i32(header_size) + fstring('None')
            out += u32(lc.FILTER_EDITOR_ONLY) + i32(len(self.names)) + i32(names_at) + i32(0) + i32(0)
            out += i32(len(self.exports)) + i32(exports_at) + i32(len(self.imports)) + i32(imports_at)
            out += i32(0) + i32(0) + i32(0) + i32(0) + i32(0) + b'\0' * 16
            out += i32(1) + i32(len(self.exports)) + i32(len(self.names))
            for _ in range(2):
                out += struct.pack('<3HI', 4, 26, 2, 0) + fstring('++UE4+Release-4.26')
            out += u32(0) + i32(0) + u32(0) + i32(0) + i32(0) + struct.pack('<q', bulk_start)
            out += i32(0) + i32(0) + i32(0) + i32(0)
            return out

        size = len(summary(0, 0, 0, 0))
        names_at = size
        imports_at = names_at + len(names)
        exports_at = imports_at + len(imports)
        header_size = exports_at + 104 * len(self.exports)
        exports = b''
        offset = header_size
        for item in self.exports:
            exports += i32(item['class']) + i32(0) + i32(item['template']) + i32(item['outer']) + self.name(item['name'])
            exports += u32(item['flags']) + struct.pack('<qq', len(item['body']), offset)
            exports += b'\0' * 12 + b'\0' * 16 + u32(0) + i32(0) + i32(0) + i32(-1) + b'\0' * 16
            offset += len(item['body'])
        header = summary(header_size, names_at, imports_at, exports_at) + names + imports + exports
        assert len(header) == header_size
        path = Path(path)
        path.parent.mkdir(parents=True, exist_ok=True)
        path.write_bytes(header)
        path.with_suffix('.uexp').write_bytes(body + u32(lc.MAGIC))


def level_native(w, actors):
    out = i32(0) + i32(len(actors)) + b''.join(i32(a) for a in actors)
    out += fstring('') + fstring('') + fstring('/Engine/Maps/Entry') + fstring('') + i32(0) + i32(7777) + i32(1)
    out += i32(0) + i32(0) + i32(0) + i32(0) + i32(0)  # model, its components, script actor, nav list
    out += f32(0, 0, 0, 0) + i32(0) + i32(0) + i32(0)  # no precomputed visibility
    out += f32(0) + f32(0, 0, 0, 0, 0, 0) + b'\0' + i32(0) + i32(0) + i32(0) + i32(0)  # no distance field
    return out


def write_level(folder, stem, *, folder_name='Maps', mobility='EComponentMobility::Static', ao_mask=True,
                light_guid=50, lod_guid=10, extra_actors=0, actor_name='Rock', build_id=70, light=True,
                ws_note=None):
    """A persistent level with one mesh actor and a world settings actor, and its build data with one lit mesh."""
    content = Path(folder) / 'Proj' / 'Content'
    package = f'/Game/{folder_name}/{stem}_P'
    build_package = package + '_BuiltData'

    w = PackageWriter()
    world_cls, world_default = w.script_class('/Script/Engine', 'World')
    level_cls, level_default = w.script_class('/Script/Engine', 'Level')
    settings_cls, settings_default = w.script_class('/Script/Engine', 'WorldSettings')
    actor_cls, actor_default = w.script_class('/Script/Engine', 'StaticMeshActor')
    mesh_cls, mesh_default = w.script_class('/Script/Engine', 'StaticMeshComponent')
    light_cls, light_default = w.script_class('/Script/Engine', 'PointLightComponent')
    mesh_top = w.import_('/Script/CoreUObject', 'Package', 0, '/Game/Meshes/SM_Rock')
    mesh_asset = w.import_('/Script/Engine', 'StaticMesh', mesh_top, 'SM_Rock')
    build_top = w.import_('/Script/CoreUObject', 'Package', 0, build_package)
    build_asset = w.import_('/Script/Engine', 'MapBuildDataRegistry', build_top, f'{stem}_P_BuiltData')

    world = w.export(world_cls, 0, f'{stem}_P', world_default, 0x1)
    level = w.export(level_cls, world, 'PersistentLevel', level_default)
    settings = w.export(settings_cls, level, 'WorldSettings', settings_default)
    actor = w.export(actor_cls, level, actor_name, actor_default)
    mesh = w.export(mesh_cls, actor, 'StaticMeshComponent0', mesh_default)
    point = w.export(light_cls, actor, 'PointLight', light_default) if light else 0
    actors = [settings, actor]
    for number in range(extra_actors):
        other = w.export(actor_cls, level, f'Extra{number}', actor_default)
        w.set_body(other, w.end() + i32(0))
        actors.append(other)

    w.set_body(world, w.tag('PersistentLevel', 'ObjectProperty', i32(level)) + w.end() +
               i32(0) + i32(level) + i32(0) + i32(0))
    w.set_body(level, w.tag('WorldSettings', 'ObjectProperty', i32(settings)) +
               w.tag('LevelBuildDataId', 'StructProperty', guid(build_id), struct_name='Guid') +
               w.tag('MapBuildData', 'ObjectProperty', i32(build_asset)) + w.end() + level_native(w, actors))
    w.set_body(settings, w.tag('bEnableNavigationSystem', 'BoolProperty', b'', bool_value=False) +
               w.tag('VisibilityCellSize', 'IntProperty', i32(100)) +
               w.tag('KillZ', 'FloatProperty', f32(-1000)) +
               (w.tag('Note', 'StrProperty', fstring(ws_note)) if ws_note is not None else b'') +
               w.tag('DefaultGameMode', 'ObjectProperty', i32(0)) + w.end() + i32(0))
    w.set_body(actor, w.tag('StaticMeshComponent', 'ObjectProperty', i32(mesh)) +
               w.tag('RootComponent', 'ObjectProperty', i32(mesh)) +
               w.tag('Tags', 'ArrayProperty', i32(2) + w.name('Ground') + w.name('Hard'), details=['NameProperty']) +
               w.end() + i32(0))
    materials = i32(1) + i32(0)
    w.set_body(mesh, w.tag('StaticMesh', 'ObjectProperty', i32(mesh_asset)) +
               w.tag('Mobility', 'EnumProperty', w.name(mobility), details=['EComponentMobility']) +
               w.tag('RelativeLocation', 'StructProperty', f32(1, 2, 3), struct_name='Vector') +
               w.tag('OverrideMaterials', 'ArrayProperty', materials, details=['ObjectProperty']) +
               w.tag('BodyInstance', 'StructProperty',
                     w.tag('CollisionProfileName', 'NameProperty', w.name('BlockAll')) +
                     w.tag('ObjectType', 'ByteProperty', w.name('ECC_WorldStatic'), details=['ECollisionChannel']) +
                     w.end(), struct_name='BodyInstance') +
               w.tag('C4Stencil', 'ByteProperty', b'\x03', details=['None']) +
               w.tag('Note', 'StrProperty', fstring('rock')) +
               w.end() + i32(0) + i32(1) + b'\0\0' + guid(lod_guid) + b'\0')
    if point:
        w.set_body(point, w.tag('LightGuid', 'StructProperty', guid(light_guid), struct_name='Guid') +
                   w.tag('Intensity', 'FloatProperty', f32(5000)) + w.end() + i32(0))
    w.write(content / folder_name / f'{stem}_P.umap')

    b = PackageWriter()
    registry_cls, registry_default = b.script_class('/Script/Engine', 'MapBuildDataRegistry')
    texture_cls, texture_default = b.script_class('/Script/Engine', 'LightMapTexture2D')
    registry = b.export(registry_cls, 0, f'{stem}_P_BuiltData', registry_default, 0x3)
    hq = b.export(texture_cls, registry, 'HQ_Lightmap0', texture_default)
    sky = b.export(texture_cls, registry, 'SkyOcclusion0', texture_default)
    ao = b.export(texture_cls, registry, 'AOMaterialMask0', texture_default) if ao_mask else 0
    mesh_entry = guid(lod_guid) + u32(2) + i32(0) + i32(hq) + i32(0) + i32(sky) + i32(ao)
    mesh_entry += f32(*([1.0] * 32)) + f32(1, 1, 0, 0) + u32(1) * 4 + f32(0, 0, 0, 0) + i32(0)
    mesh_entry += u32(0) + i32(0) + i32(0) + i32(0)  # no shadow map, no irrelevant lights, no instances
    layer = lambda size, fmt: i32(size) + b'\x01' * size + fstring(fmt)
    vlm = guid(build_id) + u32(1) + f32(0, 0, 0, 100, 100, 100) + b'\x01' + i32(4) + i32(4) + i32(4)
    vlm += layer(4, 'PF_R8G8B8A8_UINT') + i32(4) + i32(5) + i32(5) + i32(5)
    vlm += b''.join(layer(8, 'PF_R8G8B8A8') for _ in range(11)) + i32(0) + i32(0)
    light_record = guid(light_guid) + i32(0) + f32(*([0.0] * 16)) + i32(2) + i32(2) + i32(4) + b'\0' * 8
    native = i32(0) + b'\x01\x00' + i32(1) + mesh_entry + i32(0) + i32(1) + vlm + i32(1) + light_record
    native += i32(0) + i32(0)
    b.set_body(registry, b.tag('LevelLightingQuality', 'ByteProperty', b.name('Quality_Production'),
                               details=['ELightingBuildQuality']) + b.end() + native)
    for texture, fmt, size in ((hq, 'PF_DXT5', 16), (sky, 'PF_DXT1', 8), (ao, 'PF_BC4', 8)):
        if not texture:
            continue
        payload = i32(0) + bytes([1, 0, 1, 0]) + i32(1) + b.name(fmt) + struct.pack('<q', 0) + i32(4) + i32(4)
        payload += u32(1) + fstring(fmt) + i32(0) + i32(1) + i32(1) + u32(0x40) + i32(size) + i32(size)
        payload += struct.pack('<q', 0) + b'\x07' * size + i32(4) + i32(4) + i32(1) + i32(0) + b.name('None') + u32(1)
        b.set_body(texture, b.tag('SRGB', 'BoolProperty', b'', bool_value=False) + b.end() + payload)
    b.write(content / folder_name / f'{stem}_P_BuiltData.uasset')
    return content / folder_name / f'{stem}_P.umap'


class Fixture(unittest.TestCase):
    def setUp(self):
        self.temp = tempfile.TemporaryDirectory()
        self.root = Path(self.temp.name)

    def tearDown(self):
        self.temp.cleanup()

    def level(self, name, **options):
        return write_level(self.root / name, options.pop('stem', 'Stage'), **options)


class ReadingTests(Fixture):
    def test_reads_names_imports_and_exports(self):
        package = lc.Package.load(self.level('a'))
        self.assertEqual(package.name, '/Game/Maps/Stage_P')
        paths = [package.export_path(i) for i in range(1, len(package.exports) + 1)]
        self.assertIn('Stage_P.PersistentLevel.Rock.StaticMeshComponent0', paths)
        self.assertEqual(package.class_of(paths.index('Stage_P.PersistentLevel.Rock') + 1),
                         '/Script/Engine.StaticMeshActor')

    def test_refuses_a_package_that_is_not_cooked_legacy(self):
        path = self.level('a')
        data = bytearray(path.read_bytes())
        data[4:8] = i32(-6)
        path.write_bytes(bytes(data))
        with self.assertRaises(lc.ReadError):
            lc.Package.load(path)

    def test_properties_and_native_data_become_fields(self):
        level_set = lc.LevelSet(self.level('a'))
        objects = lc.flatten(level_set)['P']
        mesh = objects['<stem>_P.PersistentLevel.Rock.StaticMeshComponent0'][1]
        self.assertEqual(mesh['props.Mobility'], 'EComponentMobility::Static')
        self.assertEqual(mesh['props.RelativeLocation'], '(X=1, Y=2, Z=3)')
        self.assertEqual(mesh['props.BodyInstance.CollisionProfileName'], 'BlockAll')
        self.assertEqual(mesh['props.BodyInstance.ObjectType'], 'ECC_WorldStatic')
        self.assertEqual(mesh['props.C4Stencil'], '3')
        self.assertEqual(mesh['props.OverrideMaterials[0]'], 'None')
        self.assertEqual(mesh['props.Note'], '"rock"')
        self.assertEqual(mesh['props.StaticMesh'], '/Game/Meshes/SM_Rock.SM_Rock')
        self.assertEqual(mesh['native.LOD[0].MapBuildDataId'], 'guid:' + GUID_TEXT(10))
        self.assertEqual(mesh['native.LOD[0].Build.LightMap.HQ'], 'PF_DXT5')
        self.assertEqual(mesh['native.LOD[0].Build.LightMap.AOMask'], 'PF_BC4')
        self.assertEqual(mesh['native.LOD[0].Build.LightMap.LQ'], 'none')
        self.assertEqual(mesh['native.LOD[0].Build.ShadowMap'], 'none')
        actor = objects['<stem>_P.PersistentLevel.Rock'][1]
        self.assertEqual([actor['props.Tags[0]'], actor['props.Tags[1]']], ['Ground', 'Hard'])
        settings = objects['<stem>_P.PersistentLevel.WorldSettings'][1]
        self.assertEqual(settings['props.bEnableNavigationSystem'], 'false')
        self.assertEqual(settings['props.KillZ'], '-1000')
        level = objects['<stem>_P.PersistentLevel'][1]
        self.assertEqual(level['native.Actors.#count'], '2')
        self.assertEqual(level['native.Actors{self:<stem>_P.PersistentLevel.Rock}'], 'listed')
        self.assertEqual(level['native.URL.Map'], '/Engine/Maps/Entry')
        self.assertEqual(level['native.Visibility.Buckets'], '0')
        self.assertEqual(level['native.Build.VolumetricLightmap'], 'found')
        world = objects['<stem>_P'][1]
        self.assertEqual(world['native.PersistentLevel'], 'self:<stem>_P.PersistentLevel')
        light = objects['<stem>_P.PersistentLevel.Rock.PointLight'][1]
        self.assertEqual(light['native.Build.Light'], 'channel 0, depth 2x2')
        self.assertFalse([f for o in objects.values() for f in o[1] if f.startswith('!')])

    def test_build_data_is_summed_up(self):
        level_set = lc.LevelSet(self.level('a'))
        build = lc.flatten(level_set)['P_BuiltData']
        registry = build['<stem>_P_BuiltData'][1]
        self.assertEqual(registry['props.LevelLightingQuality'], 'Quality_Production')
        self.assertEqual(registry['native.Meshes'], '1')
        self.assertEqual(registry['native.Meshes.WithAOMask'], '1')
        self.assertEqual(registry['native.Meshes.WithSkyOcclusion'], '1')
        self.assertEqual(registry['native.VolumetricLightmap[0].BrickSize'], '4')
        self.assertEqual(registry['native.Lights'], '1')
        self.assertEqual(registry['native.Meshes.NotReferencedByLevel'], '0')
        texture = build['<stem>_P_BuiltData.HQ_Lightmap0'][1]
        self.assertEqual(texture['native.Platform[PF_DXT5].Size'], '4x4')
        self.assertEqual(texture['native.LightMapFlags'], '1')

    def test_a_component_whose_build_data_is_gone_says_so(self):
        path = self.level('a')
        other = self.level('b', lod_guid=99)
        path.with_name('Stage_P_BuiltData.uexp').write_bytes(other.with_name('Stage_P_BuiltData.uexp').read_bytes())
        path.with_name('Stage_P_BuiltData.uasset').write_bytes(other.with_name('Stage_P_BuiltData.uasset').read_bytes())
        level_set = lc.LevelSet(path)
        mesh = lc.flatten(level_set)['P']['<stem>_P.PersistentLevel.Rock.StaticMeshComponent0'][1]
        self.assertEqual(mesh['native.LOD[0].Build'], 'missing from build data')

    def test_a_property_that_cannot_be_read_is_kept_as_bytes(self):
        w = PackageWriter()
        cls, default = w.script_class('/Script/Engine', 'Actor')
        actor = w.export(cls, 0, 'Thing', default)
        broken = w.tag('Odd', 'StructProperty', b'\xff' * 6, struct_name='SomethingNative')
        w.set_body(actor, broken + w.tag('After', 'IntProperty', i32(5)) + w.end() + i32(0))
        path = self.root / 'Proj/Content/Odd.uasset'
        w.write(path)
        objects = lc.read_package_objects(lc.Package.load(path), lc.Context())
        fields = objects['Thing'].fields.items
        self.assertIn('~props.Odd', fields)
        self.assertIn('!props.Odd', fields)
        self.assertEqual(fields['props.After'], '5')


class MatchedTests(Fixture):
    def test_a_copy_at_another_path_has_no_differences(self):
        a = lc.LevelSet(self.level('a'))
        b = lc.LevelSet(self.level('b', stem='Other', folder_name='Mods/mine/Stages'))
        result = lc.compare_matched(a, b)
        for role, entry in result['roles'].items():
            self.assertEqual((entry['only_in_a'], entry['only_in_b'], entry['differences']), ([], [], []), role)
        self.assertEqual(sorted(result['roles']), ['P', 'P_BuiltData'])

    def test_differences_are_said_field_by_field(self):
        a = lc.LevelSet(self.level('a'))
        b = lc.LevelSet(self.level('b', mobility='EComponentMobility::Movable', ao_mask=False, extra_actors=1))
        result = lc.compare_matched(a, b)
        p = result['roles']['P']
        fields = {(d['path'].rsplit('.', 1)[-1], d['field']): (d['a'], d['b']) for d in p['differences']}
        self.assertEqual(fields[('StaticMeshComponent0', 'props.Mobility')],
                         ('EComponentMobility::Static', 'EComponentMobility::Movable'))
        self.assertEqual(fields[('StaticMeshComponent0', 'native.LOD[0].Build.LightMap.AOMask')], ('PF_BC4', 'none'))
        self.assertEqual([o['path'] for o in p['only_in_b']], ['<stem>_P.PersistentLevel.Extra0'])
        build = result['roles']['P_BuiltData']
        self.assertEqual([o['path'] for o in build['only_in_a']], ['<stem>_P_BuiltData.AOMaterialMask0'])
        report = lc.matched_report(result)
        self.assertIn('props.Mobility', report)
        self.assertIn('only in B: 1 x /Script/Engine.StaticMeshActor', report)

    def test_new_ids_are_kept_apart(self):
        a = lc.LevelSet(self.level('a'))
        b = lc.LevelSet(self.level('b', light_guid=60, lod_guid=20, build_id=80))
        result = lc.compare_matched(a, b)
        p = result['roles']['P']
        self.assertEqual(p['differences'], [])
        self.assertEqual({d['field'] for d in p['identity']},
                         {'props.LightGuid', 'native.LOD[0].MapBuildDataId', 'props.LevelBuildDataId'})


class ByKindTests(Fixture):
    def test_what_every_stock_level_shares(self):
        stock = [lc.LevelSet(self.level(f's{n}', stem=f'Stock{n}', build_id=70 + 10 * n)) for n in range(3)]
        creator = lc.LevelSet(self.level('c', stem='Mine', folder_name='Mods/mine', mobility='EComponentMobility::Movable',
                                         ao_mask=False, actor_name='Boulder', light=False))
        result = lc.compare_by_kind(creator, stock)
        rules = {(r['kind'], r['field']): r for r in result['field_rules']}
        mobility = rules[('StaticMeshActor/StaticMeshComponent:StaticMeshComponent', 'props.Mobility')]
        self.assertEqual(mobility['stock'], 'EComponentMobility::Static')
        self.assertEqual(mobility['creator'], {'EComponentMobility::Movable': 1})
        self.assertEqual(rules[('StaticMeshActor/StaticMeshComponent:StaticMeshComponent',
                                'native.LOD[0].Build.LightMap.AOMask')]['stock'], 'PF_BC4')
        self.assertEqual(rules[('MapBuildDataRegistry', 'native.Meshes.WithAOMask')]['creator'], {'0': 1})
        self.assertIn('StaticMeshActor/PointLight:PointLightComponent', {k['kind'] for k in result['missing_kinds']})
        # Each stock level has its own build id, so no rule is made of it.
        self.assertNotIn(('Level', 'props.LevelBuildDataId'), rules)
        self.assertIn('props.Mobility', lc.by_kind_report(result))

    def test_an_id_every_stock_level_shares_is_said_apart(self):
        stock = [lc.LevelSet(self.level(f's{n}', stem=f'Stock{n}')) for n in range(2)]
        creator = lc.LevelSet(self.level('c', stem='Mine', build_id=90))
        result = lc.compare_by_kind(creator, stock)
        self.assertEqual([(r['kind'], r['field']) for r in result['id_rules']], [('Level', 'props.LevelBuildDataId')])

    def test_a_number_outside_the_stock_range(self):
        stock = [lc.LevelSet(self.level(f's{n}', stem=f'Stock{n}', extra_actors=n)) for n in range(2)]
        inside = lc.compare_by_kind(lc.LevelSet(self.level('c', stem='Mine', extra_actors=1)), stock)
        self.assertEqual(inside['ranges'], [])
        outside = lc.compare_by_kind(lc.LevelSet(self.level('d', stem='Mine', extra_actors=3)), stock)
        self.assertEqual([(r['field'], r['stock_min'], r['stock_max'], r['creator']) for r in outside['ranges']],
                         [('native.Actors.#count', '2', '3', '5')])

    def test_field_set_in_every_stock_level_to_varying_values_is_reported_when_missing(self):
        stock = [lc.LevelSet(self.level(f's{n}', stem=f'Stock{n}', ws_note=f'VPP_{n}')) for n in range(2)]
        missing = lc.compare_by_kind(lc.LevelSet(self.level('c', stem='Mine')), stock)
        rules = {(r['kind'], r['field']): r for r in missing['present_rules']}
        self.assertIn(('WorldSettings', 'props.Note'), rules)
        self.assertEqual(rules[('WorldSettings', 'props.Note')]['creator_missing'], 1)
        self.assertIn('props.Note', lc.by_kind_report(missing))
        present = lc.compare_by_kind(lc.LevelSet(self.level('d', stem='Mine', ws_note='VPP_9')), stock)
        self.assertNotIn(('WorldSettings', 'props.Note'), {(r['kind'], r['field']) for r in present['present_rules']})


class DumpTests(unittest.TestCase):
    def test_identity_fields_are_left_out(self):
        a = {'objects': [{'level': 'P', 'actor': 'Rock', 'component': 'Mesh', 'class': 'StaticMeshComponent',
                          'transform': [1, 2, 3], 'fields': {'Mobility': 'Static', 'address': '0x1', 'Stencil': 3}}]}
        b = {'objects': [{'level': 'P', 'actor': 'Rock', 'component': 'Mesh', 'class': 'StaticMeshComponent',
                          'transform': [1, 2, 3], 'fields': {'Mobility': 'Movable', 'address': '0x2', 'Stencil': 3}},
                         {'level': 'P', 'actor': 'Mark', 'component': '', 'class': 'TargetPoint', 'fields': {}}]}
        result = lc.compare_dumps(a, b)
        self.assertEqual([d['field'] for d in result['differences']], ['fields.Mobility'])
        self.assertEqual(len(result['only_in_b']), 1)
        self.assertEqual(lc.compare_dumps(a, b, ignore=['Mobility'])['differences'], [])

    def test_a_copy_of_the_world_at_another_path_pairs(self):
        def dump(world, folder, onion_level):
            return {'world': f'{world}_P', 'world_path': f'{folder}/{world}_P', 'objects': [
                {'level': 'P', 'actor': 'Onion', 'actor_label': 'GOnion_C#42', 'component': '', 'class': 'GOnion_C',
                 'placement': 42, 'path': f'{folder}/{world}_P.{world}_P:PersistentLevel.GOnion_C_7',
                 'fields': {'Material': f'{folder}/Materials/M_{world}.M_{world}', 'Level': onion_level}}]}
        same = lc.compare_dumps(dump('Cave003_F00', '/Game/Carrot4/Maps/Cave003', 1),
                                dump('Mine', '/Game/Mods/mine/Stages', 1))
        self.assertEqual((same['only_in_a'], same['only_in_b'], same['differences']), ([], [], []))
        moved = lc.compare_dumps(dump('Cave003_F00', '/Game/Carrot4/Maps/Cave003', 1),
                                 dump('Mine', '/Game/Mods/mine/Stages', 2))
        self.assertEqual([(d['field'], d['a'], d['b']) for d in moved['differences']], [('fields.Level', 1, 2)])


class CameraTests(Fixture):
    def test_views_point_at_the_level(self):
        views = {v['name']: v for v in lc.camera_points(lc.LevelSet(self.level('a')))}
        self.assertEqual(views['lit']['point'], {'x': 1.0, 'y': 2.0, 'z': 3.0})
        self.assertIn('StaticMeshActor (Rock', views['lit']['what'])
        self.assertEqual(views['overview']['point'], {'x': 1.0, 'y': 2.0, 'z': 3.0})
        self.assertNotIn('start', views)


class FetchTests(unittest.TestCase):
    def test_pages_are_joined_into_one_dump(self):
        import socket
        import threading
        server = socket.socket(socket.AF_INET, socket.SOCK_DGRAM)
        server.bind(('127.0.0.1', 0))
        server.settimeout(5)
        dump = json.dumps({'world': 'Stage_P', 'objects': [{'level': 'P', 'actor': 'Rock'}]})
        pages = [dump[:20], dump[20:]]

        def serve():
            for _ in range(3):
                data, address = server.recvfrom(65535)
                request = json.loads(data)
                if request['eval'].startswith('return level_dump.page('):
                    value = pages[int(request['eval'][len('return level_dump.page('):-1]) - 1]
                else:
                    value = {'world': 'Stage_P', 'objects': 1, 'chars': len(dump), 'pages': 2}
                text = json.dumps({'id': request['id'], 'ok': True, 'value': value})
                # The second answer comes in two parts, as the Dev Server splits a long reply.
                if request['id'] == 2:
                    for n, part in enumerate((text[:10], text[10:]), 1):
                        server.sendto(json.dumps({'id': 2, 'part': n, 'of': 2, 'text': part}).encode(), address)
                else:
                    server.sendto(text.encode(), address)

        thread = threading.Thread(target=serve)
        thread.start()
        with tempfile.TemporaryDirectory() as folder:
            script = Path(folder) / 'dump.lua'
            script.write_text('return level_dump.run()', encoding='utf-8')
            out = Path(folder) / 'dump.json'
            summary = lc.fetch_dump(script, out, port=server.getsockname()[1], timeout=5)
            thread.join()
            server.close()
            self.assertEqual(summary['pages'], 2)
            self.assertEqual(json.loads(out.read_text(encoding='utf-8'))['objects'][0]['actor'], 'Rock')


class CommandLineTests(Fixture):
    def test_matched_writes_its_report_and_json(self):
        a, b = self.level('a'), self.level('b', mobility='EComponentMobility::Movable')
        out = self.root / 'out.json'
        report = self.root / 'out.txt'
        with redirect_stdout(io.StringIO()):
            self.assertEqual(lc.main(['matched', str(a), str(b), '--json', str(out), '--report', str(report)]), 0)
        self.assertIn('props.Mobility', report.read_text(encoding='utf-8'))
        self.assertIn('P', json.loads(out.read_text(encoding='utf-8'))['roles'])

    def test_show_lists_objects(self):
        text = io.StringIO()
        with redirect_stdout(text):
            lc.main(['show', str(self.level('a')), '--object', 'Rock'])
        self.assertIn('props.Mobility = EComponentMobility::Static', text.getvalue())


if __name__ == '__main__':
    unittest.main()
