"""Compile the ordered factory XML files into a constexpr C++ bank."""

import json
import math
from pathlib import Path
import sys
import xml.etree.ElementTree as ET


PRESET_VERSION = '1'
PRESET_PARAMETER_COUNT = 43


def read(path):
    root = ET.parse(path).getroot()
    if root.tag != 'SoftLotus' or root.get('version') != PRESET_VERSION or root.get('name') != path.stem:
        raise ValueError(f'{path}: invalid preset header or filename')
    values = {}
    for entry in root:
        if entry.tag in values or len(entry) or not entry.text:
            raise ValueError(f'{path}: duplicate or invalid {entry.tag}')
        value = float(entry.text)
        if not math.isfinite(value):
            raise ValueError(f'{path}: non-finite {entry.tag}')
        values[entry.tag] = value
    if len(values) != PRESET_PARAMETER_COUNT:
        raise ValueError(f'{path}: expected {PRESET_PARAMETER_COUNT} preset parameters')
    return values


def factory_xml(path, version):
    # Preserve the authored bytes so the plug-in can recognize local edits.
    data = path.read_bytes()
    header = f'<SoftLotus version="{PRESET_VERSION}"'.encode('ascii')
    stamp = f' pluginVersion="{version}"'.encode('ascii')
    if data.count(header) != 1 or b'pluginVersion=' in data:
        raise ValueError(f'{path}: expected a factory source without a build stamp')
    return data.replace(header, header + stamp, 1)


def generate(files, version, destination):
    bank = [(path, read(path)) for path in files]
    keys = list(bank[0][1])
    lines = ['// Generated from resources/presets in host program order.',
             f'static_assert(parameterSpecs.size() + effects::fxSpecs.size() == {len(keys)});']
    for i, key in enumerate(keys):
        lines.append(f'static_assert(parameterKey({i}) == {json.dumps(key)});')
    lines.append(f'inline constexpr std::array<FactoryPreset, {len(bank)}> factoryPresets {{{{')
    for path, values in bank:
        if values.keys() != bank[0][1].keys():
            raise ValueError(f'{path}: inconsistent parameter keys')
        numbers = ', '.join(f'{values[key]}f' for key in keys)
        lines.append(f'    makeFactoryPreset({json.dumps(path.stem)}, {{ {numbers} }}),')
    lines.extend(['}};', 'inline constexpr std::array<std::string_view, factoryPresets.size()> factoryXML {{'])
    destination.mkdir(parents=True, exist_ok=True)
    for path, _ in bank:
        xml = factory_xml(path, version)
        target = destination / path.name
        if not target.exists() or target.read_bytes() != xml:
            target.write_bytes(xml)
        lines.append('    ' + json.dumps(xml.decode('utf-8')) + ',')
    return '\n'.join(lines + ['}};', ''])


if __name__ == '__main__':
    _, output, destination, version, *files = sys.argv
    output = Path(output)
    content = generate(map(Path, files), version, Path(destination))
    if not output.exists() or output.read_text(encoding='utf-8') != content:
        output.write_text(content, encoding='utf-8')
