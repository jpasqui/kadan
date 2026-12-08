"""Compare cooked UE 4.26 levels, field by field.

    python -I tools/level_compare.py matched GAME_P.umap EXPORT_P.umap [--json out.json] [--report out.txt]
    python -I tools/level_compare.py by-kind CREATOR_P.umap STOCK_P.umap [STOCK_P.umap ...] [--json ...] [--report ...]
    python -I tools/level_compare.py show LEVEL_P.umap [--role P] [--object TEXT]
    python -I tools/level_compare.py dump-diff GAME.json EXPORT.json [--ignore FIELD ...]

Input is what `retoc to-legacy --version UE4_26` writes: a persistent level (.umap and .uexp) under
<out>/<Project>/Content/..., with its sublevels and _BuiltData packages beside it. A level set is the persistent
level, the sublevels its world streams and the build data each level names.

Every object becomes a flat list of fields: its class, outer and archetype, its tagged properties, and the native
data this file can read (a level's actors and precomputed visibility, a world's streaming levels, the lighting
build data, light and shadow map textures, collision formats, and for each static mesh component the build data
its levels of detail point at). Native data this file can't read is kept only as a byte count and a digest, under
a field that starts with '~'.

matched pairs two sets of the same level: packages by role (P, a sublevel's suffix, or either with _BuiltData),
objects by their path inside the package. The level's folder and its name are written <root> and <stem>, so a copy
at another path still pairs. Every field that differs and every object on one side only is reported.

by-kind compares one creator level with stock levels of its kind. It reports what every stock level has or sets
the same way, where the creator level differs: kinds of object every stock level has, fields every stock object of
a kind sets alike, and numbers of the level's own settings that fall outside the range of the stock levels.

dump-diff compares two JSON dumps written by tools/level_dump.lua in the game, leaving out identity fields.

Read game and mod files with `python -I`. This file imports nothing outside the standard library.
"""
import argparse
import collections
import hashlib
import json
import math
import os
from pathlib import Path
import re
import struct
import sys

MAGIC = 0x9E2A83C1
FILTER_EDITOR_ONLY = 0x80000000


class ReadError(Exception):
    def __init__(self, code, offset=0):
        super().__init__(f'{code} at {offset}')
        self.code = code
        self.offset = offset


# ---------------------------------------------------------------------------------------------------------------
# Bytes


class Reader:
    def __init__(self, data, start=0, end=None):
        self.data = data
        self.pos = start
        self.end = len(data) if end is None else end
        if start < 0 or self.end > len(data) or start > self.end:
            raise ReadError('invalid-bounds', start)

    def left(self):
        return self.end - self.pos

    def need(self, size):
        if size < 0 or size > self.end - self.pos:
            raise ReadError('truncated', self.pos)

    def skip(self, size):
        self.need(size)
        self.pos += size

    def raw(self, size):
        self.need(size)
        value = self.data[self.pos:self.pos + size]
        self.pos += size
        return bytes(value)

    def unpack(self, fmt):
        size = struct.calcsize(fmt)
        self.need(size)
        value = struct.unpack_from(fmt, self.data, self.pos)
        self.pos += size
        return value

    def u8(self):
        return self.unpack('<B')[0]

    def i8(self):
        return self.unpack('<b')[0]

    def u16(self):
        return self.unpack('<H')[0]

    def i16(self):
        return self.unpack('<h')[0]

    def u32(self):
        return self.unpack('<I')[0]

    def i32(self):
        return self.unpack('<i')[0]

    def u64(self):
        return self.unpack('<Q')[0]

    def i64(self):
        return self.unpack('<q')[0]

    def f32(self):
        return self.unpack('<f')[0]

    def f64(self):
        return self.unpack('<d')[0]

    def count(self, maximum=10000000, element=0):
        at = self.pos
        value = self.i32()
        if value < 0 or value > maximum or (element and value * element > self.left()):
            raise ReadError('invalid-count', at)
        return value

    def bool32(self):
        at = self.pos
        value = self.u32()
        if value > 1:
            raise ReadError('invalid-bool', at)
        return value == 1

    def string(self):
        at = self.pos
        length = self.i32()
        if length == 0:
            return ''
        if length < 0:
            units = -length
            if units > 1000000:
                raise ReadError('oversized-string', at)
            raw = self.raw(units * 2)
            if raw[-2:] != b'\0\0':
                raise ReadError('unterminated-string', at)
            return raw[:-2].decode('utf-16-le', errors='replace')
        if length > 1000000:
            raise ReadError('oversized-string', at)
        raw = self.raw(length)
        if raw[-1:] != b'\0':
            raise ReadError('unterminated-string', at)
        return raw[:-1].decode('utf-8', errors='replace')

    def guid(self):
        return guid_text(self.raw(16))

    def done(self, what):
        if self.pos != self.end:
            raise ReadError(f'unread-{what}', self.pos)


def guid_text(raw):
    return ''.join(f'{word:08X}' for word in struct.unpack('<4I', raw))


def number(value):
    """A float as the shortest text that reads back as the same 32-bit float."""
    if isinstance(value, bool):
        return 'true' if value else 'false'
    if isinstance(value, int):
        return str(value)
    if math.isnan(value):
        return 'nan'
    if math.isinf(value):
        return 'inf' if value > 0 else '-inf'
    for digits in range(6, 10):
        text = f'{value:.{digits}g}'
        if struct.unpack('<f', struct.pack('<f', float(text)))[0] == value:
            return text
    return repr(value)


def digest(data):
    return hashlib.sha1(data).hexdigest()[:16]


# ---------------------------------------------------------------------------------------------------------------
# Packages


class Package:
    """One legacy package: its summary, names, imports and exports, and the bytes of its body and bulk file."""

    def __init__(self, header, body, bulk=None, name='', path=None):
        self.header = header
        self.body = body
        self.bulk = bulk
        self.name = name
        self.path = path
        self.read_summary()

    @classmethod
    def load(cls, path, name=None):
        path = Path(path)
        header = path.read_bytes()
        body_path = path.with_suffix('.uexp')
        body = body_path.read_bytes() if body_path.exists() else b''
        bulk_path = path.with_suffix('.ubulk')
        bulk = bulk_path.read_bytes() if bulk_path.exists() else None
        return cls(header, body, bulk, name or package_name(path), path)

    def read_summary(self):
        r = Reader(self.header)
        if r.u32() != MAGIC:
            raise ReadError('not-a-package', 0)
        legacy, ue3, ue4, licensee = r.i32(), r.i32(), r.i32(), r.i32()
        if legacy != -7 or ue3 != 0 or ue4 != 0 or licensee != 0:
            raise ReadError('unsupported-legacy-version', 4)
        r.skip(r.count(1000) * 20)
        self.header_size = r.i32()
        if self.header_size != len(self.header):
            raise ReadError('header-size-mismatch', r.pos)
        self.folder = r.string()
        self.flags = r.u32()
        if not self.flags & FILTER_EDITOR_ONLY:
            raise ReadError('package-not-cooked', r.pos)
        name_count, names_at = r.i32(), r.i32()
        r.skip(8)  # gatherable text
        export_count, exports_at = r.i32(), r.i32()
        import_count, imports_at = r.i32(), r.i32()
        r.skip(4)  # depends
        soft_count, soft_at = r.i32(), r.i32()
        r.skip(24)  # searchable names, thumbnails, package guid
        tables = [at for count, at in ((name_count, names_at), (export_count, exports_at),
                                       (import_count, imports_at), (soft_count, soft_at)) if count]
        tail = Reader(self.header, r.pos, min(tables) if tables else len(self.header))
        tail.skip(tail.count(1000) * 8)  # generations
        for _ in range(2):  # saved by and compatible with: three u16, a u32, a branch name
            tail.skip(10)
            tail.string()
        if tail.u32() != 0 or tail.count(100000) != 0:
            raise ReadError('compressed-package', tail.pos)
        tail.skip(4)  # package source
        for _ in range(tail.count(1000)):
            tail.string()
        tail.skip(4)  # asset registry data
        self.bulk_start = tail.i64()

        names = Reader(self.header, names_at)
        self.names = []
        for _ in range(name_count):
            self.names.append(names.string())
            names.skip(4)
        imports = Reader(self.header, imports_at, imports_at + import_count * 28)
        self.imports = []
        for _ in range(import_count):
            class_package, class_name = self.fname(imports), self.fname(imports)
            outer = imports.i32()
            self.imports.append({'class_package': class_package, 'class': class_name, 'outer': outer,
                                 'name': self.fname(imports)})
        exports = Reader(self.header, exports_at, exports_at + export_count * 104)
        self.exports = []
        for _ in range(export_count):
            item = {'class': exports.i32(), 'super': exports.i32(), 'template': exports.i32(),
                    'outer': exports.i32(), 'name': self.fname(exports), 'flags': exports.u32()}
            size, offset = exports.i64(), exports.i64()
            item['filters'] = exports.unpack('<3i')
            exports.skip(16)  # package guid
            item['package_flags'] = exports.u32()
            item['not_always_loaded'], item['is_asset'] = exports.i32(), exports.i32()
            exports.skip(4 + 16)  # dependencies
            if offset < len(self.header) or offset - len(self.header) + size > len(self.body):
                raise ReadError('export-out-of-bounds', exports.pos)
            item['offset'] = offset - len(self.header)
            item['size'] = size
            self.exports.append(item)
        self.path_cache = {}

    def fname(self, r):
        at = r.pos
        index, suffix = r.i32(), r.i32()
        if index < 0 or index >= len(self.names) or suffix < 0:
            raise ReadError('invalid-name', at)
        return self.names[index] if suffix == 0 else f'{self.names[index]}_{suffix - 1}'

    def chain(self, index):
        """The names from the outermost object down to this one."""
        parts, seen = [], set()
        while index:
            if index in seen or len(seen) > 4096:
                raise ReadError('outer-cycle')
            seen.add(index)
            if index < 0:
                if -index > len(self.imports):
                    raise ReadError('invalid-import', index)
                item = self.imports[-index - 1]
            else:
                if index > len(self.exports):
                    raise ReadError('invalid-export', index)
                item = self.exports[index - 1]
            parts.append(item['name'])
            index = item['outer']
        return list(reversed(parts))

    def reference(self, index):
        """An import as its full path, an export as self: and its path inside the package, 0 as None."""
        if index == 0:
            return 'None'
        if index in self.path_cache:
            return self.path_cache[index]
        parts = self.chain(index)
        if index < 0:
            top = parts[0]
            text = top + ('.' + '.'.join(parts[1:]) if len(parts) > 1 else '')
        else:
            # An export whose outermost object is an import (rare) still names that import's package.
            outer = index
            while outer > 0:
                outer = self.exports[outer - 1]['outer']
            text = ('self:' if outer == 0 else '') + '.'.join(parts)
        self.path_cache[index] = text
        return text

    def class_of(self, index):
        """The class path of an export or import."""
        if index > 0:
            return self.reference(self.exports[index - 1]['class'])
        if index < 0:
            item = self.imports[-index - 1]
            return f"{item['class_package']}.{item['class']}"
        return 'None'

    def export_path(self, index):
        return '.'.join(self.chain(index))

    def bulk_range(self, flags, size, offset, inline_at):
        """The bytes of a bulk payload, or None when they are elsewhere."""
        at_end, separate, no_fixup = flags & 0x1, flags & 0x100, flags & 0x10000
        if flags & 0x20 or size == 0:
            return b''
        if not at_end:
            return self.body[inline_at:inline_at + size]
        if not no_fixup:
            offset += self.bulk_start
        if separate:
            if flags & 0x800 or flags & 0x1000 or self.bulk is None:
                return None
            return self.bulk[offset:offset + size] if offset + size <= len(self.bulk) else None
        offset -= len(self.header)
        return self.body[offset:offset + size] if 0 <= offset and offset + size <= len(self.body) else None


def package_name(path):
    """/Game/... from a file under <Project>/Content/..."""
    parts = Path(path).with_suffix('').parts
    for index in range(len(parts) - 1, -1, -1):
        if parts[index] == 'Content':
            return '/Game/' + '/'.join(parts[index + 1:])
    return '/' + Path(path).stem


def package_file(content_root, name):
    if not name.startswith('/Game/'):
        return None
    base = Path(content_root, *name[len('/Game/'):].split('/'))
    for suffix in ('.umap', '.uasset'):
        if base.with_suffix(suffix).exists():
            return base.with_suffix(suffix)
    return None


def content_root(path):
    parts = Path(path).parts
    for index in range(len(parts) - 1, -1, -1):
        if parts[index] == 'Content':
            return Path(*parts[:index + 1])
    raise ReadError('not-under-content')


# ---------------------------------------------------------------------------------------------------------------
# Tagged properties

NATIVE_LAYOUTS = {
    'Vector': ('<3f', ('X', 'Y', 'Z')), 'Rotator': ('<3f', ('Pitch', 'Yaw', 'Roll')),
    'Vector2D': ('<2f', ('X', 'Y')), 'Vector4': ('<4f', ('X', 'Y', 'Z', 'W')), 'Quat': ('<4f', ('X', 'Y', 'Z', 'W')),
    'LinearColor': ('<4f', ('R', 'G', 'B', 'A')), 'Color': ('<4B', ('B', 'G', 'R', 'A')),
    'IntPoint': ('<2i', ('X', 'Y')), 'IntVector': ('<3i', ('X', 'Y', 'Z')), 'Plane': ('<4f', ('X', 'Y', 'Z', 'W')),
    'NavAgentSelector': ('<I', ('PackedBits',)),
}
PLAIN_TYPES = {'IntProperty': '<i', 'Int8Property': '<b', 'Int16Property': '<h', 'Int64Property': '<q',
               'UInt16Property': '<H', 'UInt32Property': '<I', 'UInt64Property': '<Q', 'FloatProperty': '<f',
               'DoubleProperty': '<d'}
OBJECT_TYPES = {'ObjectProperty', 'ClassProperty', 'WeakObjectProperty', 'InterfaceProperty'}
LARGE_ARRAY = 256


class Tag:
    __slots__ = ('name', 'type', 'size', 'index', 'detail', 'bool_value', 'payload')


def read_tag(package, r):
    tag = Tag()
    tag.name = package.fname(r)
    if tag.name == 'None':
        return None
    tag.type = package.fname(r)
    tag.size, tag.index = r.i32(), r.i32()
    if tag.size < 0 or tag.index < 0:
        raise ReadError('invalid-tag', r.pos)
    tag.detail = []
    tag.bool_value = None
    if tag.type == 'StructProperty':
        tag.detail = [package.fname(r)]
        r.skip(16)
    elif tag.type in ('ByteProperty', 'EnumProperty', 'ArrayProperty', 'SetProperty'):
        tag.detail = [package.fname(r)]
    elif tag.type == 'MapProperty':
        tag.detail = [package.fname(r), package.fname(r)]
    elif tag.type == 'BoolProperty':
        tag.bool_value = r.u8()
        if tag.bool_value > 1:
            raise ReadError('invalid-bool-tag', r.pos)
    has_guid = r.u8()
    if has_guid > 1:
        raise ReadError('invalid-guid-flag', r.pos)
    if has_guid:
        r.skip(16)
    tag.payload = r.pos
    r.need(tag.size)
    return tag


class Fields:
    """An ordered list of field paths and their values as text."""

    def __init__(self):
        self.items = collections.OrderedDict()

    def put(self, key, value):
        self.items[key] = value

    def raw(self, key, data):
        self.items['~' + key] = f'{len(data)} bytes {digest(data)}'


def read_properties(package, start, end, out, prefix, depth=0):
    """Tagged properties from start up to their None, each written into out. Returns where they end."""
    r = Reader(package.body, start, end)
    seen = 0
    while True:
        tag = read_tag(package, r)
        if tag is None:
            return r.pos
        seen += 1
        if seen > 100000:
            raise ReadError('property-count', r.pos)
        key = f'{prefix}{tag.name}' + (f'[{tag.index}]' if tag.index else '')
        try:
            property_value(package, tag, out, key, depth)
        except ReadError as error:
            out.raw(key, package.body[tag.payload:tag.payload + tag.size])
            out.put('!' + key, error.code)
        r.pos = tag.payload + tag.size


def property_value(package, tag, out, key, depth):
    r = Reader(package.body, tag.payload, tag.payload + tag.size)
    kind = tag.type
    if kind == 'BoolProperty':
        out.put(key, 'true' if tag.bool_value else 'false')
        return
    if kind == 'StructProperty':
        struct_value(package, r, tag.detail[0], out, key, depth, sized=True)
        r.done('struct')
        return
    if kind in ('ArrayProperty', 'SetProperty', 'MapProperty'):
        collection_value(package, r, tag, out, key, depth)
        return
    out.put(key, element_value(package, r, kind, tag.detail[0] if tag.detail else 'None', tag.size))
    r.done('property')


def element_value(package, r, kind, enum='None', size=None):
    """One value of a simple type as text."""
    if kind in PLAIN_TYPES:
        return number(r.unpack(PLAIN_TYPES[kind])[0])
    if kind == 'ByteProperty':
        if size == 8 or (size is None and enum != 'None'):
            return package.fname(r)
        return str(r.u8())
    if kind in ('NameProperty', 'EnumProperty'):
        return package.fname(r)
    if kind == 'BoolProperty':
        return 'true' if r.u8() else 'false'
    if kind == 'StrProperty':
        return json.dumps(r.string(), ensure_ascii=False)
    if kind in OBJECT_TYPES:
        return package.reference(r.i32())
    if kind in ('SoftObjectProperty', 'SoftClassProperty'):
        path, sub = package.fname(r), r.string()
        return path + (':' + sub if sub else '')
    if kind == 'LazyObjectProperty':
        return 'lazy:' + r.guid()
    if kind == 'TextProperty':
        return text_value(package, r, size)
    if kind == 'DelegateProperty':
        target = package.reference(r.i32())
        return f'{target}::{package.fname(r)}'
    if kind in ('MulticastDelegateProperty', 'MulticastInlineDelegateProperty', 'MulticastSparseDelegateProperty'):
        items = []
        for _ in range(r.count(65536)):
            target = package.reference(r.i32())
            items.append(f'{target}::{package.fname(r)}')
        return '[' + ', '.join(items) + ']'
    if kind == 'FieldPathProperty':
        parts = [package.fname(r) for _ in range(r.count(64))]
        return '.'.join(parts) + '@' + package.reference(r.i32())
    raise ReadError(f'unsupported-{kind}', r.pos)


def text_value(package, r, size):
    start = r.pos
    flags, history = r.u32(), r.i8()
    if history == -1:
        if r.bool32():
            return 'text:' + json.dumps(r.string(), ensure_ascii=False)
        return 'text:none'
    if history == 0:
        namespace, key, source = r.string(), r.string(), r.string()
        return f'text:{json.dumps(namespace)}/{json.dumps(key)}={json.dumps(source, ensure_ascii=False)}'
    if history == 11:
        table, key = package.fname(r), r.string()
        return f'text:table {table}/{json.dumps(key)}'
    if size is None:
        raise ReadError('text-history', r.pos)
    rest = r.raw(start + size - r.pos)
    return f'text:history {history} flags {flags} {digest(rest)}'


def struct_value(package, r, name, out, key, depth, sized=False):
    """A struct where the reader is. Native ones member by member, others as tagged properties."""
    if depth > 24:
        raise ReadError('depth', r.pos)
    if name in NATIVE_LAYOUTS:
        fmt, members = NATIVE_LAYOUTS[name]
        values = r.unpack(fmt)
        out.put(key, '(' + ', '.join(f'{m}={number(v)}' for m, v in zip(members, values)) + ')')
        return
    if name == 'Guid':
        out.put(key, 'guid:' + r.guid())
        return
    if name in ('SoftObjectPath', 'SoftClassPath'):
        path, sub = package.fname(r), r.string()
        out.put(key, path + (':' + sub if sub else ''))
        return
    if name in ('GameplayTag', 'SmartName'):
        out.put(key, package.fname(r))
        return
    if name == 'GameplayTagContainer':
        tags = [package.fname(r) for _ in range(r.count(100000))]
        out.put(key, '[' + ', '.join(tags) + ']')
        return
    if name == 'Box':
        values = r.unpack('<6f')
        valid = r.u8()
        out.put(key, f'(Min=({", ".join(number(v) for v in values[:3])}), '
                     f'Max=({", ".join(number(v) for v in values[3:])}), IsValid={valid})')
        return
    if name == 'Box2D':
        values = r.unpack('<4f')
        valid = r.u8()
        out.put(key, '(' + ', '.join(number(v) for v in values) + f', IsValid={valid})')
        return
    if name in ('PerPlatformFloat', 'PerPlatformInt', 'PerPlatformBool'):
        if r.bool32() is not True:
            raise ReadError('per-platform-not-cooked', r.pos)
        value = r.f32() if name == 'PerPlatformFloat' else r.i32()
        out.put(key, number(value) if name != 'PerPlatformBool' else ('true' if value else 'false'))
        return
    if name in ('RichCurveKey', 'SimpleCurveKey'):
        if name == 'RichCurveKey':
            modes = r.unpack('<3B')
            values = r.unpack('<6f')
            out.put(key, f'(modes={modes[0]},{modes[1]},{modes[2]}, ' + ', '.join(number(v) for v in values) + ')')
        else:
            out.put(key, '(' + ', '.join(number(v) for v in r.unpack('<2f')) + ')')
        return
    if name in ('FrameNumber',):
        out.put(key, str(r.i32()))
        return
    if name in ('DateTime', 'Timespan'):
        out.put(key, str(r.i64()))
        return
    if name == 'Matrix':
        out.put(key, '(' + ', '.join(number(v) for v in r.unpack('<16f')) + ')')
        return
    if name.endswith('MaterialInput') or name == 'ExpressionInput':
        if not sized:
            raise ReadError('material-input-in-collection', r.pos)
        out.raw(key, r.raw(r.left()))
        return
    end = read_properties(package, r.pos, r.end, out, key + '.', depth + 1)
    r.pos = end


def collection_value(package, r, tag, out, key, depth):
    end = r.end
    if tag.type in ('SetProperty', 'MapProperty'):
        if r.count(1000000) != 0:
            raise ReadError('collection-removals', r.pos)
    count = r.count(10000000)
    inner = tag.detail[0]
    if tag.type == 'MapProperty':
        key_type, value_type = tag.detail
        if 'StructProperty' in (key_type, value_type):
            # A cooked map doesn't name its structs, so they can't be read without the class.
            out.put(key + '.#count', str(count))
            out.raw(key, r.raw(r.left()))
            return
        pairs = []
        for _ in range(count):
            pairs.append((element_value(package, r, key_type), element_value(package, r, value_type)))
        r.done('map')
        write_list(out, key, [f'{k}: {v}' for k, v in sorted(pairs)], sort=False)
        return
    if inner == 'StructProperty':
        inner_tag = read_tag(package, r)
        if inner_tag is None or inner_tag.type != 'StructProperty':
            raise ReadError('struct-array-descriptor', r.pos)
        struct_name = inner_tag.detail[0]
        elements = Reader(package.body, inner_tag.payload, inner_tag.payload + inner_tag.size)
        if count > LARGE_ARRAY:
            out.put(key + '.#count', str(count))
            out.raw(key, elements.raw(elements.left()))
            return
        out.put(key + '.#count', str(count))
        for index in range(count):
            struct_value(package, elements, struct_name, out, f'{key}[{index}]', depth + 1)
        elements.done('struct-array')
        if elements.end != end:
            raise ReadError('struct-array-size', elements.end)
        return
    values = []
    for _ in range(count):
        values.append(element_value(package, r, inner))
    r.done('array')
    write_list(out, key, values, sort=tag.type == 'SetProperty')


def write_list(out, key, values, sort):
    if sort:
        values = sorted(values)
    out.put(key + '.#count', str(len(values)))
    if len(values) > LARGE_ARRAY:
        out.put('~' + key, digest('\n'.join(values).encode()))
        return
    for index, value in enumerate(values):
        out.put(f'{key}[{index}]', value)


# ---------------------------------------------------------------------------------------------------------------
# Native data that follows the properties


def object_id(r):
    """Every object's properties end with a flag that says whether a 16-byte id follows."""
    flag = r.i32()
    if flag not in (0, 1):
        raise ReadError('object-id-flag', r.pos - 4)
    return r.guid() if flag else None


def references(package, r):
    return [package.reference(r.i32()) for _ in range(r.count(1000000, 4))]


def read_level(package, r, out, ctx):
    object_id(r)
    actors = references(package, r)
    out.put('native.Actors.#count', str(len(actors)))
    out.put('native.Actors.#none', str(actors.count('None')))
    for actor in sorted(set(actors) - {'None'}):
        out.put(f'native.Actors{{{actor}}}', 'listed')
    ctx.level_actors = [a for a in actors if a != 'None']
    url = {'Protocol': r.string(), 'Host': r.string(), 'Map': r.string(), 'Portal': r.string()}
    url['Options'] = '[' + ', '.join(r.string() for _ in range(r.count(4096))) + ']'
    url['Port'], url['Valid'] = r.i32(), r.i32()
    for name, value in url.items():
        out.put(f'native.URL.{name}', str(value))
    out.put('native.Model', package.reference(r.i32()))
    components = references(package, r)
    write_list(out, 'native.ModelComponents', components, sort=False)
    out.put('native.LevelScriptActor', package.reference(r.i32()))
    out.put('native.NavListStart', package.reference(r.i32()))
    out.put('native.NavListEnd', package.reference(r.i32()))
    # Precomputed visibility: an origin, two cell sizes, the bucket size and count, then the buckets.
    start = r.pos
    origin = r.unpack('<2f')
    size_xy, size_z, bucket_size, bucket_count = r.f32(), r.f32(), r.i32(), r.i32()
    buckets = r.count(10000000)
    cells = chunks = compressed = stored = uncompressed = 0
    for _ in range(buckets):
        r.i32()  # cell data size
        n = r.count(10000000, 16)
        cells += n
        r.skip(n * 16)
        for _ in range(r.count(10000000)):
            chunks += 1
            compressed += r.bool32()
            uncompressed += r.i32()
            data = r.count(1 << 30)
            stored += data
            r.skip(data)
    visibility = package.body[start:r.pos]
    out.put('native.Visibility.Buckets', str(buckets))
    if buckets:
        out.put('native.Visibility.Origin', f'({number(origin[0])}, {number(origin[1])})')
        out.put('native.Visibility.CellSize', f'({number(size_xy)}, {number(size_z)})')
        out.put('native.Visibility.BucketSize', str(bucket_size))
        out.put('native.Visibility.NumBuckets', str(bucket_count))
        out.put('native.Visibility.Cells', str(cells))
        out.put('native.Visibility.Chunks', str(chunks))
        out.put('native.Visibility.CompressedChunks', str(compressed))
        out.put('native.Visibility.StoredBytes', str(stored))
        out.put('native.Visibility.UncompressedBytes', str(uncompressed))
        out.put('native.Visibility.#digest', digest(visibility))
    # The distance field: its largest distance, a box, three sizes, then its values.
    max_distance = r.f32()
    box = r.unpack('<6f')
    r.u8()
    sizes = r.unpack('<3i')
    values = r.count(100000000, 4)
    data = r.raw(values * 4)
    out.put('native.DistanceField.Values', str(values))
    if values:
        out.put('native.DistanceField.MaxDistance', number(max_distance))
        out.put('native.DistanceField.Box', '(' + ', '.join(number(v) for v in box) + ')')
        out.put('native.DistanceField.Size', '(' + ', '.join(str(v) for v in sizes) + ')')
        out.put('native.DistanceField.#digest', digest(data))


def read_world(package, r, out, ctx):
    object_id(r)
    out.put('native.PersistentLevel', package.reference(r.i32()))
    write_list(out, 'native.ExtraReferencedObjects', references(package, r), sort=True)
    write_list(out, 'native.StreamingLevels', references(package, r), sort=False)


def read_model(package, r, out, ctx):
    object_id(r)
    strip_global, strip_class = r.u8(), r.u8()
    if not strip_global & 1 or strip_global > 3 or strip_class > 1:
        raise ReadError('model-not-cooked', r.pos)
    out.put('native.Bounds', '(' + ', '.join(number(v) for v in r.unpack('<7f')) + ')')
    counts = {}
    for name, size in (('Vectors', 12), ('Points', 12), ('Nodes', 64)):
        element = r.i32()
        n = r.count(100000000)
        if n and element != size:
            raise ReadError('model-element-size', r.pos)
        r.skip(n * size)
        counts[name] = n
    counts['Surfaces'] = n = r.count(100000000, 56)
    r.skip(n * 56)
    element = r.i32()
    counts['Verts'] = n = r.count(100000000)
    r.skip(n * 24)
    r.i32()
    r.bool32()
    r.bool32()
    r.i32()
    if not strip_class & 1:
        counts['BufferVertices'] = n = r.count(100000000, 36)
        r.skip(n * 36)
    out.put('native.LightingGuid', 'guid:' + r.guid())
    counts['LightmassSettings'] = n = r.count(100000000, 36)
    r.skip(n * 36)
    for name, value in counts.items():
        out.put(f'native.{name}', str(value))


def static_mesh_lods(package, r, out, ctx):
    object_id(r)
    lods = r.count(64)
    out.put('native.LODs', str(lods))
    for lod in range(lods):
        strip_global, strip_class = r.u8(), r.u8()
        if strip_global > 3 or strip_class > 1:
            raise ReadError('strip-flags', r.pos)
        if not strip_global & 2:
            build_id = r.guid()
            out.put(f'native.LOD[{lod}].MapBuildDataId', 'guid:' + build_id)
            ctx.mesh_build_ids.append((out, f'native.LOD[{lod}]', build_id))
        if not strip_class & 1:
            painted = r.u8()
            if painted == 1:
                raise ReadError('painted-vertex-colors', r.pos)
            if painted > 1:
                raise ReadError('painted-flag', r.pos)


def read_static_mesh_component(package, r, out, ctx):
    static_mesh_lods(package, r, out, ctx)


def read_instanced(hierarchical):
    def read(package, r, out, ctx):
        static_mesh_lods(package, r, out, ctx)
        cooked = r.bool32()
        element, count = r.i32(), r.count(10000000)
        if count and element != 64:
            raise ReadError('instance-element-size', r.pos)
        instances = r.raw(count * 64)
        out.put('native.Instances', str(count))
        out.put('native.Instances.#digest', digest(instances))
        element, custom = r.i32(), r.count(100000000)
        r.skip(custom * 4)
        out.put('native.CustomData', str(custom))
        out.put('native.Cooked', 'true' if cooked else 'false')
        if cooked:
            drawn_bytes = r.u64()
            start = r.pos
            r.skip(drawn_bytes)
            out.put('native.DrawnBytes', str(drawn_bytes))
            if drawn_bytes:
                inner = Reader(package.body, start, start + drawn_bytes)
                inner.bool32()
                out.put('native.Drawn', str(inner.i32()))
        if hierarchical:
            element, clusters = r.i32(), r.count(100000000)
            r.skip(clusters * 64)
            out.put('native.Clusters', str(clusters))
    return read


def read_foliage_actor(package, r, out, ctx):
    object_id(r)
    placed = []
    for _ in range(r.count(100000)):
        foliage_type = package.reference(r.i32())
        kind = r.u8()
        if kind != 1:
            raise ReadError('foliage-kind', r.pos)
        placed.append(f'{foliage_type} -> {package.reference(r.i32())}')
    write_list(out, 'native.Foliage', placed, sort=True)


def read_body_setup(package, r, out, ctx):
    object_id(r)
    out.put('native.BodySetupGuid', 'guid:' + r.guid())
    cooked = r.bool32()
    out.put('native.Cooked', 'true' if cooked else 'false')
    if not cooked:
        return
    out.put('native.HasCookedCollision', 'true' if r.bool32() else 'false')
    formats = []
    for _ in range(r.count(8)):
        name = package.fname(r)
        flags, size, offset, data = bulk_header(package, r)
        formats.append(name)
        out.put(f'native.Format[{name}].Size', str(size))
        if data is not None:
            out.put(f'native.Format[{name}].#digest', digest(data))
    out.put('native.Formats', '[' + ', '.join(formats) + ']')


def bulk_header(package, r):
    flags = r.u32()
    if flags & 0x4000:
        raise ReadError('duplicate-bulk', r.pos)
    if flags & 0x2000:
        count, size = r.i64(), r.i64()
    else:
        count, size = r.i32(), r.i32()
    offset = r.i64()
    if flags & 0x8000:
        r.u16()
    data = package.bulk_range(flags, size, offset, r.pos)
    if not flags & 0x1 and not flags & 0x20:
        r.skip(size)
    return flags, size, offset, data


TEXTURE_CLASSES = {'/Script/Engine.Texture2D', '/Script/Engine.LightMapTexture2D',
                   '/Script/Engine.ShadowMapTexture2D', '/Script/Engine.TextureCube',
                   '/Script/Engine.VirtualTexture2D'}


def read_texture(package, r, out, ctx, lightmap=False):
    object_id(r)
    strip = r.unpack('<4B')
    cooked = r.bool32()
    if not cooked:
        raise ReadError('texture-not-cooked', r.pos)
    summary = []
    while True:
        format_name = package.fname(r)
        if format_name == 'None':
            break
        skip_at = r.pos
        r.i64()
        width, height, packed = r.i32(), r.i32(), r.u32()
        pixel = r.string()
        if packed & 0x40000000:
            r.u32()
            r.u32()
        first_mip = r.i32()
        mips = r.count(32)
        sizes, digests = [], hashlib.sha1()
        for mip in range(mips):
            if r.i32() != 1:
                raise ReadError('texture-mip-not-cooked', r.pos)
            flags, size, offset, data = bulk_header(package, r)
            x, y, z = r.i32(), r.i32(), r.i32()
            sizes.append(f'{x}x{y}:{size}')
            digests.update(data if data is not None else b'?')
        if r.i32() != 0:
            raise ReadError('virtual-texture', r.pos)
        prefix = f'native.Platform[{format_name}]'
        out.put(prefix + '.Size', f'{width}x{height}')
        out.put(prefix + '.Format', pixel)
        out.put(prefix + '.Slices', str(packed & 0x3FFFFFFF))
        out.put(prefix + '.FirstMip', str(first_mip))
        out.put(prefix + '.Mips', str(mips))
        out.put(prefix + '.MipSizes', ' '.join(sizes))
        out.put(prefix + '.#digest', digests.hexdigest()[:16])
        summary.append(f'{width}x{height} {pixel} {mips} mips')
    if lightmap:
        out.put('native.LightMapFlags', str(r.u32()))
    ctx.textures[out.path] = '; '.join(summary)


# The lighting build data of a level ------------------------------------------------------------------------


def read_registry(package, r, out, ctx):
    if object_id(r) is not None:
        raise ReadError('registry-object-id', r.pos)
    strip_global, strip_class = r.u8(), r.u8()
    if strip_global != 1 or strip_class != 0:
        raise ReadError('registry-strip-flags', r.pos)
    registry = {'meshes': {}, 'lights': {}, 'volumes': 0, 'vlm': [], 'reflections': [], 'skies': []}

    def guids():
        return [r.guid() for _ in range(r.count(100000, 16))]

    def texture():
        return package.reference(r.i32())

    meshes = r.count(1000000)
    for _ in range(meshes):
        key = r.guid()
        mesh = {}
        kind = r.u32()
        if kind not in (0, 2):
            raise ReadError('lightmap-kind', r.pos)
        if kind == 2:
            light = {'lights': guids(), 'textures': [texture() for _ in range(4)]}
            light['scale_add'] = r.unpack('<32f')
            light['coordinate'] = r.unpack('<4f')
            light['channels'] = [r.bool32() for _ in range(4)]
            light['penumbra'] = r.unpack('<4f')
            if r.i32() != 0:
                raise ReadError('virtual-lightmap', r.pos)
            mesh['light'] = light
        kind = r.u32()
        if kind not in (0, 2):
            raise ReadError('shadowmap-kind', r.pos)
        if kind == 2:
            shadow = {'lights': guids(), 'texture': texture(), 'coordinate': r.unpack('<4f'),
                      'channels': [r.bool32() for _ in range(4)], 'penumbra': r.unpack('<4f')}
            mesh['shadow'] = shadow
        mesh['irrelevant'] = guids()
        element, count = r.i32(), r.count(1000000)
        if count and element != 16:
            raise ReadError('per-instance-size', r.pos)
        mesh['per_instance'] = count
        r.skip(count * 16)
        if key in registry['meshes']:
            raise ReadError('duplicate-mesh-guid', r.pos)
        registry['meshes'][key] = mesh

    volume_start = r.pos
    volumes = r.count(100000)
    registry['volume_keys'] = []
    for _ in range(volumes):
        registry['volume_keys'].append(r.guid())
        if r.bool32() and r.bool32():
            r.unpack('<6f')
            r.u8()
            r.f32()
            if r.i32() != 9:
                raise ReadError('light-volume-sh', r.pos)
            r.skip(r.count(1 << 28, 129) * 129)
            r.skip(r.count(1 << 28, 129) * 129)
    registry['volumes'] = volumes
    registry['volumes_digest'] = digest(package.body[volume_start:r.pos])

    def layer():
        size = r.count(1 << 30, 1)
        data = r.raw(size)
        return size, r.string(), data

    for _ in range(r.count(100000)):
        key = r.guid()
        entry = {'key': key}
        if r.bool32():
            box = r.unpack('<6f')
            r.u8()
            entry['bounds'] = box
            entry['indirection'] = r.unpack('<3i')
            size, fmt, data = layer()
            entry['indirection_layer'] = (size, fmt)
            entry['brick_size'] = r.i32()
            entry['brick_dimensions'] = r.unpack('<3i')
            layers = []
            hasher = hashlib.sha1(data)
            for _ in range(11):
                size, fmt, data = layer()
                layers.append((size, fmt))
                hasher.update(data)
            entry['layers'] = layers
            entry['sub_lookup'] = r.count(1 << 28, 12)
            r.skip(entry['sub_lookup'] * 12)
            entry['indirection_offsets'] = r.count(1 << 28, 4)
            r.skip(entry['indirection_offsets'] * 4)
            entry['digest'] = hasher.hexdigest()[:16]
        registry['vlm'].append(entry)

    for _ in range(r.count(100000)):
        key = r.guid()
        channel = r.i32()
        r.unpack('<16f')
        width, height = r.i32(), r.i32()
        depth = r.count(1 << 25)
        if depth != max(width, 0) * max(height, 0):
            raise ReadError('light-depth-size', r.pos)
        data = r.raw(depth * 2)
        registry['lights'][key] = {'channel': channel, 'depth': f'{width}x{height}', 'digest': digest(data)}

    for _ in range(r.count(100000)):
        key = r.guid()
        size = r.i32()
        r.f32()
        r.f32()
        data = r.raw(r.count(1 << 30))
        registry['reflections'].append((key, size, len(data), texture()))

    registry['skies'] = sorted(r.guid() for _ in range(r.count(100000, 16)))
    r.done('registry')
    ctx.registry = registry

    light_textures = collections.Counter()
    with_light = with_shadow = sky = ao = 0
    instances = 0
    for mesh in registry['meshes'].values():
        if 'light' in mesh:
            with_light += 1
            textures = mesh['light']['textures']
            sky += textures[2] != 'None'
            ao += textures[3] != 'None'
            for slot, name in zip(('HQ', 'LQ', 'SkyOcclusion', 'AOMask'), textures):
                if name != 'None':
                    light_textures[(slot, name)] += 1
        with_shadow += 'shadow' in mesh
        instances += mesh['per_instance']
    out.put('native.Meshes', str(len(registry['meshes'])))
    out.put('native.Meshes.WithLightMap', str(with_light))
    out.put('native.Meshes.WithShadowMap', str(with_shadow))
    out.put('native.Meshes.WithSkyOcclusion', str(sky))
    out.put('native.Meshes.WithAOMask', str(ao))
    out.put('native.Meshes.PerInstanceEntries', str(instances))
    for slot in ('HQ', 'LQ', 'SkyOcclusion', 'AOMask'):
        names = sorted(name for (s, name) in light_textures if s == slot)
        out.put(f'native.LightMapTextures.{slot}', str(len(names)))
    shadow_textures = sorted({m['shadow']['texture'] for m in registry['meshes'].values() if 'shadow' in m})
    out.put('native.ShadowMapTextures', str(len(shadow_textures)))
    out.put('native.LightVolumes', str(volumes))
    if volumes:
        out.put('native.LightVolumes.#digest', registry['volumes_digest'])
    out.put('native.VolumetricLightmaps', str(len(registry['vlm'])))
    for index, entry in enumerate(registry['vlm']):
        prefix = f'native.VolumetricLightmap[{index}]'
        if 'bounds' not in entry:
            out.put(prefix, 'empty')
            continue
        out.put(prefix + '.Bounds', '(' + ', '.join(number(v) for v in entry['bounds']) + ')')
        out.put(prefix + '.Indirection', '(' + ', '.join(map(str, entry['indirection'])) + ')')
        out.put(prefix + '.BrickSize', str(entry['brick_size']))
        out.put(prefix + '.BrickDimensions', '(' + ', '.join(map(str, entry['brick_dimensions'])) + ')')
        out.put(prefix + '.Layers', ' '.join(f'{size}:{fmt}' for size, fmt in entry['layers']))
        out.put(prefix + '.#digest', entry['digest'])
    out.put('native.Lights', str(len(registry['lights'])))
    out.put('native.Reflections', str(len(registry['reflections'])))
    out.put('native.Skies', str(len(registry['skies'])))


# Which reader follows the properties of each class. A class not named here keeps its native bytes as a digest.
NATIVE_READERS = {
    '/Script/Engine.Level': read_level,
    '/Script/Engine.World': read_world,
    '/Script/Engine.Model': read_model,
    '/Script/Engine.StaticMeshComponent': read_static_mesh_component,
    '/Script/Engine.SplineMeshComponent': read_static_mesh_component,
    '/Script/Engine.InstancedStaticMeshComponent': read_instanced(False),
    '/Script/Engine.HierarchicalInstancedStaticMeshComponent': read_instanced(True),
    '/Script/Foliage.FoliageInstancedStaticMeshComponent': read_instanced(True),
    '/Script/Foliage.InstancedFoliageActor': read_foliage_actor,
    '/Script/Engine.BodySetup': read_body_setup,
    '/Script/Engine.MapBuildDataRegistry': read_registry,
    '/Script/Engine.Texture2D': read_texture,
    '/Script/Engine.LightMapTexture2D': lambda p, r, o, c: read_texture(p, r, o, c, lightmap=True),
    '/Script/Engine.ShadowMapTexture2D': lambda p, r, o, c: read_texture(p, r, o, c, lightmap=True),
    '/Script/Engine.TextureCube': read_texture,
    # The game's own components. Its reflection data (1.1.1) makes them static mesh components, and the reader has
    # to use every byte, so a class that writes more than its parent is refused, not misread.
    '/Script/Carrot4.CarrotStaticMeshComponent': read_static_mesh_component,
    '/Script/Carrot4.StaticCollisionComponent': read_static_mesh_component,
    '/Script/Carrot4.CircleShadowMeshComponent': read_static_mesh_component,
}


# ---------------------------------------------------------------------------------------------------------------
# Objects and level sets


class Context:
    def __init__(self):
        self.mesh_build_ids = []
        self.light_guids = []
        self.registry = None
        self.textures = {}
        self.level_actors = []


class Obj:
    def __init__(self, path, cls):
        self.path = path
        self.cls = cls
        self.fields = Fields()
        self.fields.path = path


def read_package_objects(package, ctx):
    """Every export of a package as an Obj with its fields, by path inside the package."""
    objects = collections.OrderedDict()
    record = Obj('<package>', '<package>')
    record.fields.put('@flags', f'{package.flags & ~FILTER_EDITOR_ONLY:#x}')
    for index, item in enumerate(package.imports):
        if item['outer'] == 0:
            record.fields.put(f'imports{{{item["name"]}}}', 'package')
    for index, item in enumerate(package.imports):
        if item['outer'] != 0:
            record.fields.put(f'imports{{{package.reference(-index - 1)}}}', f"{item['class_package']}.{item['class']}")
    objects['<package>'] = record
    for index, item in enumerate(package.exports, 1):
        path = package.export_path(index)
        cls = package.class_of(index)
        obj = Obj(path, cls)
        fields = obj.fields
        fields.put('@class', cls)
        fields.put('@outer', package.reference(item['outer']))
        fields.put('@template', package.reference(item['template']))
        if item['super']:
            fields.put('@super', package.reference(item['super']))
        fields.put('@flags', f"{item['flags']:#x}")
        fields.put('@filters', ','.join(str(v) for v in item['filters']))
        fields.put('@is_asset', str(item['is_asset']))
        start, end = item['offset'], item['offset'] + item['size']
        native_start = None
        if cls.endswith('GeneratedClass') or cls == '/Script/CoreUObject.Function':
            # A class and its functions are code, kept as bytes.
            fields.raw('export', package.body[start:end])
        else:
            try:
                native_start = read_properties(package, start, end, fields, 'props.')
            except ReadError as error:
                fields.put('!props', error.code)
                fields.raw('export', package.body[start:end])
        if native_start is not None and native_start < end:
            reader = NATIVE_READERS.get(cls)
            r = Reader(package.body, native_start, end)
            if reader:
                try:
                    reader(package, r, fields, ctx)
                    r.done('native')
                except ReadError as error:
                    fields.put('!native', error.code)
                    fields.raw('native', package.body[native_start:end])
            else:
                try:
                    guid = object_id(r)
                    if guid:
                        fields.put('native.ObjectGuid', 'guid:' + guid)
                    if r.left():
                        fields.raw('native', package.body[r.pos:end])
                except ReadError:
                    fields.raw('native', package.body[native_start:end])
        if 'props.LightGuid' in fields.items:
            ctx.light_guids.append((fields, fields.items['props.LightGuid'][len('guid:'):]))
        objects[path] = obj
    return objects


class LevelPackage:
    def __init__(self, role, package):
        self.role = role
        self.package = package
        self.ctx = Context()
        self.objects = read_package_objects(package, self.ctx)


class LevelSet:
    """A persistent level, its sublevels and their build data, each read into objects."""

    def __init__(self, persistent_path):
        persistent_path = Path(persistent_path)
        self.root_dir = content_root(persistent_path)
        persistent = Package.load(persistent_path)
        self.name = persistent.name
        self.folder = self.name.rsplit('/', 1)[0]
        short = self.name.rsplit('/', 1)[1]
        self.stem = short[:-2] if short.endswith('_P') else short
        self.packages = collections.OrderedDict()
        self.missing = []
        self.add('P', persistent)
        world = self.packages['P']
        for obj in world.objects.values():
            if obj.cls.startswith('/Script/Engine.LevelStreaming'):
                asset = obj.fields.items.get('props.WorldAsset', '')
                name = asset.split('.')[0].split(':')[0]
                if not name or name == 'None':
                    continue
                path = package_file(self.root_dir, name)
                role = self.role_of(name)
                if path is None:
                    self.missing.append(name)
                    continue
                self.add(role, Package.load(path, name))
        for role in list(self.packages):
            self.add_build_data(role)
        self.cross_check()

    def role_of(self, name):
        short = name.rsplit('/', 1)[-1]
        if short.startswith(self.stem + '_'):
            return short[len(self.stem) + 1:]
        return short

    def add(self, role, package):
        if role in self.packages:
            role = f'{role}#{len(self.packages)}'
        self.packages[role] = LevelPackage(role, package)

    def add_build_data(self, role):
        level = self.packages[role]
        build = None
        for obj in level.objects.values():
            if obj.cls == '/Script/Engine.Level':
                build = obj.fields.items.get('props.MapBuildData')
        if not build or build == 'None' or build.startswith('self:'):
            return
        name = build.split('.')[0]
        path = package_file(self.root_dir, name)
        if path is None:
            self.missing.append(name)
            return
        package = Package.load(path, name)
        data = LevelPackage(role + '_BuiltData', package)
        self.packages[role + '_BuiltData'] = data
        level.build = data

    def cross_check(self):
        """Every lighting id a level's components point at is looked up in that level's build data."""
        for role, level in list(self.packages.items()):
            if role.endswith('_BuiltData'):
                continue
            build = getattr(level, 'build', None)
            registry = build.ctx.registry if build else None
            textures = build.ctx.textures if build else {}
            referenced = set()
            for fields, prefix, key in level.ctx.mesh_build_ids:
                if key == '0' * 32:
                    fields.put(prefix + '.Build', 'none')
                    continue
                if registry is None:
                    fields.put(prefix + '.Build', 'no build data')
                    continue
                mesh = registry['meshes'].get(key)
                if mesh is None:
                    fields.put(prefix + '.Build', 'missing from build data')
                    continue
                referenced.add(key)
                describe_mesh(fields, prefix + '.Build', mesh, build.package, textures)
            for fields, key in level.ctx.light_guids:
                if registry is None:
                    continue
                light = registry['lights'].get(key)
                if light is not None:
                    fields.put('native.Build.Light', f"channel {light['channel']}, depth {light['depth']}")
                else:
                    # A sky light's id is in the list of skies; a movable light has no record.
                    fields.put('native.Build.Light', 'sky' if key in registry['skies'] else 'none')
            # A level's volumetric lightmap and light volume are filed under the level's own build id.
            for obj in level.objects.values():
                if obj.cls != '/Script/Engine.Level' or registry is None:
                    continue
                key = obj.fields.items.get('props.LevelBuildDataId', 'guid:')[len('guid:'):]
                vlm = [entry for entry in registry['vlm'] if entry['key'] == key]
                obj.fields.put('native.Build.VolumetricLightmap',
                               ('empty' if 'bounds' not in vlm[0] else 'found') if vlm else 'none')
                obj.fields.put('native.Build.LightVolume', 'found' if key in registry['volume_keys'] else 'none')
            if registry is not None:
                unreferenced = len(set(registry['meshes']) - referenced)
                for obj in build.objects.values():
                    if obj.cls == '/Script/Engine.MapBuildDataRegistry':
                        obj.fields.put('native.Meshes.NotReferencedByLevel', str(unreferenced))


def describe_mesh(fields, prefix, mesh, package, textures):
    """What the build data holds for one level of detail of a mesh component: which textures (by pixel format, then
    by name and size) and how it maps them."""
    def texture(key, name):
        if name == 'None':
            fields.put(key, 'none')
            return
        path = name[len('self:'):] if name.startswith('self:') else name
        summary = textures.get(path, '?')
        fields.put(key, summary.split(' ')[1] if summary.count(' ') >= 1 else summary)
        fields.put(key + '.Texture', f'{package.name}.{path} ({summary})')

    light = mesh.get('light')
    if light:
        for slot, name in zip(('HQ', 'LQ', 'SkyOcclusion', 'AOMask'), light['textures']):
            texture(f'{prefix}.LightMap.{slot}', name)
        fields.put(f'{prefix}.LightMap.CoordinateScaleBias', '(' + ', '.join(number(v) for v in light['coordinate']) + ')')
        fields.put(f'{prefix}.LightMap.ScaleAdd', '(' + ', '.join(number(v) for v in light['scale_add']) + ')')
        fields.put(f'{prefix}.LightMap.Channels', ''.join('1' if c else '0' for c in light['channels']))
        fields.put(f'{prefix}.LightMap.Lights', str(len(light['lights'])))
    else:
        fields.put(f'{prefix}.LightMap', 'none')
    shadow = mesh.get('shadow')
    if shadow:
        texture(f'{prefix}.ShadowMap', shadow['texture'])
        fields.put(f'{prefix}.ShadowMap.CoordinateScaleBias', '(' + ', '.join(number(v) for v in shadow['coordinate']) + ')')
        fields.put(f'{prefix}.ShadowMap.Channels', ''.join('1' if c else '0' for c in shadow['channels']))
    else:
        fields.put(f'{prefix}.ShadowMap', 'none')
    fields.put(f'{prefix}.IrrelevantLights', str(len(mesh['irrelevant'])))
    fields.put(f'{prefix}.PerInstance', str(mesh['per_instance']))


# ---------------------------------------------------------------------------------------------------------------
# Identity


class Normalizer:
    """Writes a level set's folder as <root> and its name as <stem>, so two copies of one level compare."""

    def __init__(self, level_set):
        self.folder = level_set.folder
        self.stem = level_set.stem
        self.stem_pattern = re.compile(r'(?<![A-Za-z0-9])' + re.escape(self.stem) + r'(?![A-Za-z0-9])')

    def __call__(self, text):
        if self.folder:
            text = text.replace(self.folder + '/', '<root>/')
        return self.stem_pattern.sub('<stem>', text)


def flatten(level_set, normalize=True):
    """{role: {object path: (class, {field: value})}} with identity normalized."""
    norm = Normalizer(level_set) if normalize else (lambda text: text)
    result = collections.OrderedDict()
    for role, level in level_set.packages.items():
        objects = collections.OrderedDict()
        for path, obj in level.objects.items():
            fields = collections.OrderedDict((norm(k), norm(v)) for k, v in obj.fields.items.items())
            objects[norm(path)] = (norm(obj.cls), fields)
        result[role] = objects
    return result


def is_identity(field, a, b):
    """A difference only in ids the export makes for itself."""
    values = (a or '', b or '')
    return all(v.startswith('guid:') or v == '' for v in values) and any(v.startswith('guid:') for v in values)


# ---------------------------------------------------------------------------------------------------------------
# Matched mode


def compare_matched(a_set, b_set):
    a, b = flatten(a_set), flatten(b_set)
    result = {'a': a_set.name, 'b': b_set.name, 'missing_packages': {'a': a_set.missing, 'b': b_set.missing},
              'roles_only_in_a': [r for r in a if r not in b], 'roles_only_in_b': [r for r in b if r not in a],
              'roles': collections.OrderedDict()}
    for role in [r for r in a if r in b]:
        objects_a, objects_b = a[role], b[role]
        entry = {'only_in_a': [], 'only_in_b': [], 'differences': [], 'identity': [], 'raw': []}
        for path, (cls, _) in objects_a.items():
            if path not in objects_b:
                entry['only_in_a'].append({'path': path, 'class': cls})
        for path, (cls, _) in objects_b.items():
            if path not in objects_a:
                entry['only_in_b'].append({'path': path, 'class': cls})
        for path, (cls, fields_a) in objects_a.items():
            if path not in objects_b:
                continue
            fields_b = objects_b[path][1]
            for field in list(fields_a) + [f for f in fields_b if f not in fields_a]:
                va, vb = fields_a.get(field), fields_b.get(field)
                if va == vb:
                    continue
                item = {'path': path, 'class': cls, 'field': field, 'a': va, 'b': vb}
                if is_identity(field, va, vb):
                    entry['identity'].append(item)
                elif field.startswith('~') and va is not None and vb is not None:
                    # Unread bytes hold package indices, which change when the tables are written in another order.
                    entry['raw'].append(item)
                else:
                    entry['differences'].append(item)
        result['roles'][role] = entry
    return result


def group_differences(items):
    groups = collections.OrderedDict()
    for item in items:
        field = re.sub(r'\[\d+\]', '[]', item['field'])
        field = re.sub(r'\{[^}]*\}', '{}', field)
        key = (item['class'], field)
        groups.setdefault(key, []).append(item)
    return groups


def short(value, limit=160):
    if value is None:
        return '(not set)'
    return value if len(value) <= limit else value[:limit - 3] + '...'


def matched_report(result, limit=3):
    lines = [f"A: {result['a']}", f"B: {result['b']}", '']
    for side in ('a', 'b'):
        for name in result['missing_packages'][side]:
            lines.append(f'{side.upper()} names a package that is not there: {name}')
    for role in result['roles_only_in_a']:
        lines.append(f'Package only in A: {role}')
    for role in result['roles_only_in_b']:
        lines.append(f'Package only in B: {role}')
    for role, entry in result['roles'].items():
        total = len(entry['only_in_a']) + len(entry['only_in_b']) + len(entry['differences'])
        lines.append('')
        lines.append(f"== {role}: {total} differences, {len(entry['identity'])} in ids only")
        for side in ('a', 'b'):
            items = entry['only_in_' + side]
            by_class = collections.Counter(item['class'] for item in items)
            for cls, count in by_class.most_common():
                paths = [item['path'] for item in items if item['class'] == cls]
                lines.append(f'  only in {side.upper()}: {count} x {cls}: ' + ', '.join(paths[:limit]) +
                             (' ...' if count > limit else ''))
        for (cls, field), items in group_differences(entry['differences']).items():
            lines.append(f'  {cls} {field}: {len(items)} objects')
            for item in items[:limit]:
                lines.append(f"    {item['path']} [{item['field']}]: A {short(item['a'])} | B {short(item['b'])}")
        for label, name in (('ids only', 'identity'), ('unread bytes differ', 'raw')):
            groups = group_differences(entry[name])
            if groups:
                lines.append(f'  {label}: ' + ', '.join(f'{cls.rsplit(".", 1)[-1]} {field} x{len(items)}'
                                                       for (cls, field), items in groups.items()))
    return '\n'.join(lines) + '\n'


# ---------------------------------------------------------------------------------------------------------------
# By-kind mode

NUMBERED = re.compile(r'_?\d+$')


def role_group(role):
    base = role[:-len('_BuiltData')] if role.endswith('_BuiltData') else role
    group = 'P' if base == 'P' else 'sublevel'
    return group + ('_BuiltData' if role.endswith('_BuiltData') else '')


def kind_key(path, cls, classes):
    """What kind of object this is, without its own name: its class, and for a subobject the owner's kind and
    the subobject's name without its number."""
    # A level's own Blueprint class is named after the level.
    short_class = 'LevelScriptClass' if cls.startswith('self:') else cls.rsplit('.', 1)[-1]
    parts = path.split('.')
    if len(parts) <= 2 or parts[1] != 'PersistentLevel':
        return short_class
    if len(parts) == 3:
        return short_class
    owner = classes.get('.'.join(parts[:3]), '?').rsplit('.', 1)[-1]
    names = [NUMBERED.sub('', p) for p in parts[3:-1]] + [NUMBERED.sub('', parts[-1])]
    return f"{owner}/{'/'.join(names)}:{short_class}"


SELF_REFERENCE = re.compile(r'self:[^\s,\])]+')


def kind_value(value, classes):
    """A value with references to the level's own objects written as their class, so levels compare."""
    def class_of(match):
        cls = classes.get(match.group(0)[len('self:'):], '?')
        return 'self<' + ('LevelScriptClass' if cls.startswith('self:') else cls.rsplit('.', 1)[-1]) + '>'
    return SELF_REFERENCE.sub(class_of, value)


def kind_field(field):
    return re.sub(r'\{self:[^}]*\}', '{self}', field)


def kind_profile(level_set):
    """{(group, kind): [objects' {field: value}]} with identity and own references normalized."""
    flat = flatten(level_set)
    profile = collections.defaultdict(list)
    for role, objects in flat.items():
        classes = {path: cls for path, (cls, _) in objects.items()}
        group = role_group(role)
        for path, (cls, fields) in objects.items():
            key = (group, kind_key(path, cls, classes))
            values = {}
            for field, value in fields.items():
                if field.startswith('native.Actors{') or field.startswith('imports{') or field.startswith('@'):
                    continue
                values[kind_field(field)] = kind_value(value, classes)
            profile[key].append(values)
    return profile


NOT_SET = '(not set)'


def compare_by_kind(creator_set, stock_sets, min_share=1.0):
    creator = kind_profile(creator_set)
    stock = [kind_profile(s) for s in stock_sets]
    needed = max(1, math.ceil(min_share * len(stock)))
    result = {'creator': creator_set.name, 'stock': [s.name for s in stock_sets], 'missing_kinds': [],
              'field_rules': [], 'present_rules': [], 'id_rules': [], 'ranges': [], 'creator_only_kinds': []}
    all_keys = set(creator)
    for profile in stock:
        all_keys.update(profile)
    for key in sorted(all_keys):
        having = [p for p in stock if key in p]
        if len(having) >= needed and key not in creator:
            counts = [len(p[key]) for p in having]
            result['missing_kinds'].append({'group': key[0], 'kind': key[1], 'stock_levels': len(having),
                                            'stock_count': f'{min(counts)}-{max(counts)}'})
            continue
        if not having and key in creator:
            result['creator_only_kinds'].append({'group': key[0], 'kind': key[1], 'count': len(creator[key])})
            continue
        if key not in creator or len(having) < needed:
            continue
        fields = set()
        for profile in having:
            for values in profile[key]:
                fields.update(values)
        for values in creator[key]:
            fields.update(values)
        for field in sorted(fields):
            if field.startswith('~') or field.startswith('!') or field.endswith('#digest'):
                continue
            stock_values = collections.Counter()
            per_level = []
            for profile in having:
                level_values = {values.get(field, NOT_SET) for values in profile[key]}
                per_level.append(level_values)
                stock_values.update(level_values)
            creator_values = collections.Counter(values.get(field, NOT_SET) for values in creator[key])
            if len(stock_values) == 1:
                expected = next(iter(stock_values))
                wrong = {v: n for v, n in creator_values.items() if v != expected}
                if wrong:
                    # An id every stock level shares says they were copied from one map, not what a level needs.
                    shared_id = expected.startswith('guid:') and expected[len('guid:'):].strip('0') != ''
                    result['id_rules' if shared_id else 'field_rules'].append({
                        'group': key[0], 'kind': key[1], 'field': field, 'stock': expected,
                        'stock_levels': len(having), 'stock_objects': sum(len(p[key]) for p in having),
                        'creator': dict(collections.Counter(wrong).most_common(5)),
                        'creator_differing': sum(wrong.values()), 'creator_objects': len(creator[key])})
                continue
            if NOT_SET not in stock_values and creator_values.get(NOT_SET, 0) > 0:
                result['present_rules'].append({
                    'group': key[0], 'kind': key[1], 'field': field,
                    'stock_levels': len(having), 'stock_objects': sum(len(p[key]) for p in having),
                    'stock_examples': [v for v, _ in stock_values.most_common(4)],
                    'creator_missing': creator_values[NOT_SET], 'creator_objects': len(creator[key])})
            # A number every stock level has once: say when the creator's is outside their range.
            singles = [next(iter(v)) for v in per_level if len(v) == 1]
            if len(singles) == len(per_level) and len(creator[key]) == 1 and all(
                    len(p[key]) == 1 for p in having):
                try:
                    numbers = [float(v) for v in singles]
                    mine = float(creator[key][0].get(field, 'nan'))
                except ValueError:
                    continue
                if not (min(numbers) <= mine <= max(numbers)):
                    result['ranges'].append({'group': key[0], 'kind': key[1], 'field': field,
                                             'stock_min': number(min(numbers)), 'stock_max': number(max(numbers)),
                                             'creator': creator[key][0].get(field, NOT_SET)})
    return result


def by_kind_report(result, limit=40):
    lines = [f"Creator: {result['creator']}", f"Stock ({len(result['stock'])}): " + ', '.join(
        s.rsplit('/', 1)[-1] for s in result['stock']), '']
    lines.append(f"Kinds of object every stock level has, missing from the creator level: {len(result['missing_kinds'])}")
    for item in result['missing_kinds']:
        lines.append(f"  [{item['group']}] {item['kind']} (stock has {item['stock_count']})")
    lines.append('')
    lines.append(f"Fields every stock object of a kind sets alike, where the creator differs: {len(result['field_rules'])}")
    for item in result['field_rules']:
        values = '; '.join(f'{short(v, 80)} x{n}' for v, n in item['creator'].items())
        lines.append(f"  [{item['group']}] {item['kind']} {item['field']}: stock {short(item['stock'], 80)} "
                     f"({item['stock_objects']} objects in {item['stock_levels']} levels); creator "
                     f"{item['creator_differing']}/{item['creator_objects']}: {values}")
    if result.get('present_rules'):
        lines.append('')
        lines.append(f"Fields every stock object of a kind sets (varying values), missing from the creator: "
                     f"{len(result['present_rules'])}")
        for item in result['present_rules']:
            examples = '; '.join(short(v, 60) for v in item['stock_examples'])
            lines.append(f"  [{item['group']}] {item['kind']} {item['field']}: set in all {item['stock_levels']} "
                         f"stock levels ({item['stock_objects']} objects; e.g. {examples}); creator missing "
                         f"{item['creator_missing']}/{item['creator_objects']}")
    if result['id_rules']:
        lines.append('')
        lines.append('Ids every stock level shares, which the creator level does not: ' + ', '.join(
            f"[{item['group']}] {item['kind']} {item['field']}" for item in result['id_rules']))
    lines.append('')
    lines.append(f"Level settings outside the stock range: {len(result['ranges'])}")
    for item in result['ranges']:
        lines.append(f"  [{item['group']}] {item['kind']} {item['field']}: stock {item['stock_min']}..{item['stock_max']}, "
                     f"creator {item['creator']}")
    lines.append('')
    lines.append(f"Kinds of object no stock level has: {len(result['creator_only_kinds'])}")
    for item in result['creator_only_kinds'][:limit]:
        lines.append(f"  [{item['group']}] {item['kind']} x{item['count']}")
    if len(result['creator_only_kinds']) > limit:
        lines.append(f"  ... {len(result['creator_only_kinds']) - limit} more")
    return '\n'.join(lines) + '\n'


# ---------------------------------------------------------------------------------------------------------------
# Dumps from the game

# What names an object rather than says what it is: the paths of the game's objects change from run to run. In
# what is left, a dump's own world is written <root> and <stem>.
DUMP_IDENTITY = {'path', 'address', 'unique_id', 'object_index', 'internal_index'}
DUMP_KEYS = ('level', 'actor', 'actor_label', 'component', 'class', 'actor_class')


def dump_normalizer(dump):
    world = dump.get('world') or ''
    stem = world[:-2] if world.endswith('_P') else world
    folder = (dump.get('world_path') or '').rsplit('/', 1)[0]
    pattern = re.compile(r'(?<![A-Za-z0-9])' + re.escape(stem) + r'(?![A-Za-z0-9])') if stem else None

    def norm(value):
        if not isinstance(value, str):
            return value
        if folder:
            value = value.replace(folder + '/', '<root>/')
        return pattern.sub('<stem>', value) if pattern else value
    return norm


def dump_key(item, norm):
    return (norm(item.get('level', '')), norm(item.get('actor_label') or item.get('actor', '')),
            norm(item.get('component', '')), item.get('class', ''))


def compare_dumps(a, b, ignore=()):
    """Two dumps from tools/level_dump.lua, objects paired by level, actor (or placement), component and class."""
    ignore = set(DUMP_IDENTITY) | set(ignore)

    def index(dump):
        norm = dump_normalizer(dump)
        result = collections.OrderedDict()
        counts = collections.Counter()
        for item in dump.get('objects', []):
            key = dump_key(item, norm)
            counts[key] += 1
            flat = {}
            flatten_json({k: v for k, v in item.items() if k not in DUMP_KEYS}, '', flat)
            result[key + (counts[key],)] = {k: norm(v) for k, v in flat.items()}
        return result

    left, right = index(a), index(b)
    report = {'a': a.get('world'), 'b': b.get('world'), 'only_in_a': [], 'only_in_b': [], 'differences': []}
    for key in left:
        if key not in right:
            report['only_in_a'].append(list(key))
    for key in right:
        if key not in left:
            report['only_in_b'].append(list(key))
    for key, flat_a in left.items():
        flat_b = right.get(key)
        if flat_b is None:
            continue
        for field in sorted(set(flat_a) | set(flat_b)):
            parts = re.split(r'[.\[]', field)
            if parts[0] in ignore or (parts[0] == 'fields' and len(parts) > 1 and parts[1] in ignore):
                continue
            if flat_a.get(field) != flat_b.get(field):
                report['differences'].append({'object': list(key), 'field': field,
                                              'a': flat_a.get(field), 'b': flat_b.get(field)})
    return report


def flatten_json(value, prefix, out):
    if isinstance(value, dict):
        for k, v in value.items():
            flatten_json(v, f'{prefix}.{k}' if prefix else str(k), out)
    elif isinstance(value, list):
        for i, v in enumerate(value):
            flatten_json(v, f'{prefix}[{i}]', out)
    else:
        out[prefix] = value


def fetch_dump(script, out, host='127.0.0.1', port=47720, timeout=10.0):
    """Runs tools/level_dump.lua through Tsuchi's Dev Server, which answers only on the PC the game runs on, and
    writes the JSON it makes."""
    import socket
    sock = socket.socket(socket.AF_INET, socket.SOCK_DGRAM)
    sock.settimeout(timeout)
    counter = [0]

    def ask(source):
        counter[0] += 1
        message = {'id': counter[0], 'eval': source}
        sock.sendto(json.dumps(message).encode(), (host, port))
        parts = {}
        while True:
            reply = json.loads(sock.recvfrom(65535)[0].decode())
            if reply.get('id') != counter[0]:
                continue
            if 'part' in reply:
                parts[reply['part']] = reply['text']
                if len(parts) < reply['of']:
                    continue
                reply = json.loads(''.join(parts[i] for i in sorted(parts)))
            if not reply.get('ok'):
                raise RuntimeError(f"{reply.get('error')}: {reply.get('detail')}")
            return reply.get('value')

    with sock:
        summary = ask(Path(script).read_text(encoding='utf-8'))
        pages = [ask(f'return level_dump.page({n})') for n in range(1, int(summary['pages']) + 1)]
    text = ''.join(pages)
    json.loads(text)
    Path(out).write_text(text, encoding='utf-8')
    return summary


# ---------------------------------------------------------------------------------------------------------------
# Camera points

VECTOR = re.compile(r'\((?:X|Pitch)=([-\d.e+]+), (?:Y|Yaw)=([-\d.e+]+), (?:Z|Roll)=([-\d.e+]+)\)')


def camera_points(level_set):
    """Fixed views of a level for the game MCP's set_camera: where the captain starts, the ship, the lit mesh
    with the most lightmap texels, and the whole level from above. Points are the actors' root positions in
    centimeters; headings follow the captain."""
    actors = []
    for role, objects in flatten(level_set, normalize=False).items():
        if role.endswith('_BuiltData'):
            continue
        for path, (cls, fields) in objects.items():
            parts = path.split('.')
            if len(parts) != 3 or parts[1] != 'PersistentLevel':
                continue
            root = fields.get('props.RootComponent', 'None')
            root_fields = objects.get(root[len('self:'):], (None, {}))[1] if root.startswith('self:') else {}
            location = VECTOR.match(root_fields.get('props.RelativeLocation', '(X=0, Y=0, Z=0)'))
            rotation = VECTOR.match(root_fields.get('props.RelativeRotation', '(Pitch=0, Yaw=0, Roll=0)'))
            if not location:
                continue
            texels = 0
            for path2, (cls2, fields2) in objects.items():
                if not path2.startswith(path + '.'):
                    continue
                scale = fields2.get('native.LOD[0].Build.LightMap.CoordinateScaleBias')
                size = re.search(r'\((\d+)x(\d+) ', fields2.get('native.LOD[0].Build.LightMap.HQ.Texture', ''))
                if scale and size:
                    sx, sy = (float(v) for v in scale.strip('()').split(', ')[:2])
                    texels += abs(sx * int(size.group(1)) * sy * int(size.group(2)))
            actors.append({'role': role, 'name': parts[2], 'class': cls.rsplit('.', 1)[-1],
                           'point': tuple(float(v) for v in location.groups()),
                           'yaw': float(rotation.group(2)) if rotation else 0.0, 'texels': texels})

    def point(p):
        return {'x': round(p[0], 1), 'y': round(p[1], 1), 'z': round(p[2], 1)}

    views = []
    captain = next((a for a in actors if a['class'] == 'GAvatar_C'), None)
    heading = captain['yaw'] if captain else 0.0
    if captain:
        views.append({'name': 'start', 'what': f"the captain ({captain['name']})", 'point': point(captain['point']),
                      'heading': round(heading, 1), 'distance': 1500, 'pitch': 35})
    ship = next((a for a in actors if a['class'] in ('GPod_C', 'GPodCampSimple_C')), None)
    if ship:
        views.append({'name': 'ship', 'what': f"{ship['class']} ({ship['name']})", 'point': point(ship['point']),
                      'heading': round(heading + 180, 1), 'distance': 2000, 'pitch': 45})
    lit = max((a for a in actors if a['texels']), key=lambda a: a['texels'], default=None)
    if lit:
        views.append({'name': 'lit', 'what': f"the most lightmap texels: {lit['class']} ({lit['name']}, "
                                             f"{int(lit['texels'])} texels)",
                      'point': point(lit['point']), 'heading': round(heading + 90, 1), 'distance': 2500, 'pitch': 40})
    # The play area: where the level's actors are, leaving out those at the origin (a mesh placed there holds its
    # shape in its own coordinates) and the farthest tenth on each side.
    placed = [a['point'] for a in actors if any(abs(v) > 1 for v in a['point'])]
    if placed:
        def spread(axis):
            values = sorted(p[axis] for p in placed)
            cut = len(values) // 10
            return values[cut], values[len(values) - 1 - cut]
        (x0, x1), (y0, y1), (z0, z1) = spread(0), spread(1), spread(2)
        extent = max(x1 - x0, y1 - y0, 2000)
        views.append({'name': 'overview', 'what': f'the middle of {len(placed)} placed actors',
                      'point': point(((x0 + x1) / 2, (y0 + y1) / 2, (z0 + z1) / 2)),
                      'heading': round(heading, 1), 'distance': int(min(100000, extent * 1.2)), 'pitch': 60})
    return views


# ---------------------------------------------------------------------------------------------------------------
# Command line


def write_outputs(args, result, report):
    if args.json:
        Path(args.json).write_text(json.dumps(result, indent=1, ensure_ascii=False), encoding='utf-8')
    if args.report:
        Path(args.report).write_text(report, encoding='utf-8')
    if not args.report or args.print:
        sys.stdout.write(report)


def main(argv=None):
    parser = argparse.ArgumentParser(description=__doc__.split('\n\n')[0])
    sub = parser.add_subparsers(dest='command', required=True)
    matched = sub.add_parser('matched', help='a level and its copy, paired object by object')
    matched.add_argument('a')
    matched.add_argument('b')
    by_kind = sub.add_parser('by-kind', help='a creator level against stock levels of its kind')
    by_kind.add_argument('creator')
    by_kind.add_argument('stock', nargs='+')
    by_kind.add_argument('--min-share', type=float, default=1.0,
                         help='the share of stock levels that must agree (default: all of them)')
    show = sub.add_parser('show', help="a level set's objects and fields")
    show.add_argument('level')
    show.add_argument('--role')
    show.add_argument('--object')
    dumps = sub.add_parser('dump-diff', help='two dumps from tools/level_dump.lua')
    dumps.add_argument('a')
    dumps.add_argument('b')
    dumps.add_argument('--ignore', action='append', default=[])
    fetch = sub.add_parser('dump-fetch', help='run tools/level_dump.lua through the Dev Server on this PC')
    fetch.add_argument('out')
    fetch.add_argument('--script', default=str(Path(__file__).with_name('level_dump.lua')))
    fetch.add_argument('--port', type=int, default=47720)
    cameras = sub.add_parser('cameras', help="fixed views of a level for the game MCP's set_camera")
    cameras.add_argument('level', nargs='+')
    for command in (matched, by_kind, dumps):
        command.add_argument('--json')
        command.add_argument('--report')
        command.add_argument('--print', action='store_true', help='also print the report')
    args = parser.parse_args(argv)

    if args.command == 'matched':
        result = compare_matched(LevelSet(args.a), LevelSet(args.b))
        write_outputs(args, result, matched_report(result))
    elif args.command == 'by-kind':
        result = compare_by_kind(LevelSet(args.creator), [LevelSet(p) for p in args.stock], args.min_share)
        write_outputs(args, result, by_kind_report(result))
    elif args.command == 'show':
        level_set = LevelSet(args.level)
        for role, objects in flatten(level_set).items():
            if args.role and role != args.role:
                continue
            for path, (cls, fields) in objects.items():
                if args.object and args.object not in path:
                    continue
                print(f'## [{role}] {path} ({cls})')
                for field, value in fields.items():
                    print(f'  {field} = {short(value, 400)}')
    elif args.command == 'dump-diff':
        a = json.loads(Path(args.a).read_text(encoding='utf-8'))
        b = json.loads(Path(args.b).read_text(encoding='utf-8'))
        result = compare_dumps(a, b, args.ignore)
        lines = [f"only in A: {len(result['only_in_a'])}, only in B: {len(result['only_in_b'])}, "
                 f"fields differing: {len(result['differences'])}"]
        for key in result['only_in_a']:
            lines.append('  only in A: ' + ' / '.join(map(str, key)))
        for key in result['only_in_b']:
            lines.append('  only in B: ' + ' / '.join(map(str, key)))
        for item in result['differences']:
            lines.append(f"  {' / '.join(map(str, item['object']))} {item['field']}: "
                         f"A {item['a']} | B {item['b']}")
        write_outputs(args, result, '\n'.join(lines) + '\n')
    elif args.command == 'dump-fetch':
        summary = fetch_dump(args.script, args.out, port=args.port)
        print(f"{summary['world']}: {summary['objects']} objects, {summary['chars']} characters -> {args.out}")
    elif args.command == 'cameras':
        views = {}
        for level in args.level:
            level_set = LevelSet(level)
            views[level_set.name.rsplit('/', 1)[-1]] = camera_points(level_set)
        print(json.dumps(views, indent=1))
    return 0


if __name__ == '__main__':
    sys.exit(main())
