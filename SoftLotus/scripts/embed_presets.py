"""Compile the ordered factory XML files into a constexpr C++ bank."""

import json
import math
from pathlib import Path
import sys
import xml.etree.ElementTree as ET


def read(path):
    root = ET.parse(path).getroot()
    if root.tag != 'SoftLotus' or root.get('version') not in ('1', '2', '3') or root.get('name') != path.stem:
        raise ValueError(f'{path}: invalid preset header or filename')
    values = {}
    for entry in root:
        if entry.tag in values or len(entry) or not entry.text:
            raise ValueError(f'{path}: duplicate or invalid {entry.tag}')
        value = float(entry.text)
        if not math.isfinite(value):
            raise ValueError(f'{path}: non-finite {entry.tag}')
        values[entry.tag] = value
    if root.get('version') == '1':
        if "shimmer" in values:
            raise ValueError(f"{path}: Shimmer requires version 2")
        values["shimmer"] = 0.0
    if root.get('version') != '3':
        values.update(delaySync=0, delayLeftNote=9, delayRightNote=10)
    return values


def generate(files):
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
    for path, _ in bank:
        lines.append('    ' + json.dumps(path.read_bytes().decode('utf-8')) + ',')
    previous = []
    for slot, (path, _) in enumerate(bank):
        for old in sorted((path.parent.parent / 'previous' / path.stem).glob('*.xml')):
            previous.append((slot, old.read_text(encoding='utf-8')))
    lines.extend(['}};', 'struct PreviousFactoryXML { size_t slot; std::string_view xml; };',
                  f'inline constexpr std::array<PreviousFactoryXML, {len(previous)}> previousFactoryXML {{{{'])
    for slot, xml in previous:
        lines.append(f'    {{ {slot}, {json.dumps(xml)} }},')
    return '\n'.join(lines + ['}};', ''])


if __name__ == '__main__':
    output, *files = map(Path, sys.argv[1:])
    content = generate(files)
    if not output.exists() or output.read_text(encoding='utf-8') != content:
        output.write_text(content, encoding='utf-8')
