"""SPIR-V tool execution, interface comparison and cached assembly rewrites."""
import json
from pathlib import Path
import subprocess

from ..files import cache_matches, file_metadata, write_json


def run_tool(executable, *arguments):
    result = subprocess.run([str(executable), *map(str, arguments)], capture_output=True,
                            text=True, encoding='utf-8', errors='replace')
    if result.returncode:
        raise ValueError(f'{Path(executable).name} failed ({result.returncode}): {result.stdout}{result.stderr}')
    return result.stdout


def shader_interface(reflection):
    """Resolve type IDs; preserve member order, bindings and specialization IDs."""
    types = reflection.get('types', {})

    def shape(value):
        if isinstance(value, list):
            return [shape(item) for item in value]
        if isinstance(value, dict):
            return {key: shape(types[item]) if key == 'type' and isinstance(item, str) and item in types else shape(item)
                    for key, item in value.items() if key != 'variable_id'}
        return value

    categories = {'entryPoints', 'inputs', 'outputs', 'ubos', 'ssbos', 'images', 'separate_images',
                  'separate_samplers', 'textures', 'subpass_inputs', 'push_constants', 'specialization_constants'}
    result = {}
    for key in categories | (reflection.keys() - {'types'}):
        value = shape(reflection.get(key, []))
        result[key] = sorted(value, key=lambda item: json.dumps(item, sort_keys=True)) if isinstance(value, list) else value
    return result


def require_same_interface(before, after, label):
    if shader_interface(before) != shader_interface(after):
        raise ValueError('Shader changed the resource or stage interface: ' + label)


def transform_spirv(original, original_reflection, folder, tools, rewrite, *, parameters, dependencies=()):
    """Apply an explicit assembly transform; publish cache only after validation."""
    tools, folder = Path(tools), Path(folder)
    disassemble, assemble, validate, reflect = (
        tools / (name + '.exe') for name in ('spirv-dis', 'spirv-as', 'spirv-val', 'spirv-cross'))
    inputs = dict(parameters=parameters, files=file_metadata([
        Path(__file__), *dependencies, original, original_reflection, disassemble, assemble, validate, reflect]))
    folder.mkdir(parents=True, exist_ok=True)
    assembly, binary, reflection, stamp = (folder / name for name in
        ('module.spvasm', 'module.spv', 'reflection.json', 'transform.cache.json'))
    if not cache_matches(stamp, inputs, [assembly, binary, reflection]):
        stamp.unlink(missing_ok=True)
        code = rewrite(run_tool(disassemble, original))
        assembly.write_text(code, encoding='utf-8')
        run_tool(assemble, '--target-env', 'vulkan1.0', assembly, '-o', binary)
        run_tool(validate, '--target-env', 'vulkan1.0', binary)
        translated = json.loads(run_tool(reflect, binary, '--reflect'))
        require_same_interface(json.loads(Path(original_reflection).read_text(encoding='utf-8')),
                               translated, str(original))
        write_json(reflection, translated)
        write_json(stamp, inputs)
    return assembly, binary, reflection
