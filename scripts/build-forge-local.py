"""Offline Windows build with a complete local Minecraft 1.20.1 Forge 47.4.26 installation.
Usage: python scripts/build-forge-local.py --mc F:/mc --jdk "C:/Program Files/Java/jdk-17"
See forge/mc-1.20.1/localbuild/README.md for inputs. No game or mod libraries are redistributed.
"""
import argparse
import hashlib
import json
import os
from pathlib import Path
import shutil
import subprocess
import tempfile
from zipfile import ZipFile, ZIP_DEFLATED

ROOT = Path(__file__).resolve().parents[1]
PROJECT = ROOT / 'forge/mc-1.20.1'
VERSION = '1.20.1-Forge_47.4.26'
MCP = '1.20.1-20230612.114412'
FORGE = '1.20.1-47.4.26'
EXTRAS = {
    'common': '42c6bdf93c12cbf90f5451988dfed763ab8489ce2e40a1d843518b309ff0abaa',
    'forge': '12eed47509e3733a59135a52edd8a90807332248d292b7f1668afd42407ca01d',
}


def digest(path):
    return hashlib.sha256(path.read_bytes()).hexdigest()


def build(args, work):
    lib = args.mc.resolve() / 'libraries'
    deps = args.deps.resolve()
    java = args.jdk.resolve() / 'bin/java.exe'
    javac = java.with_name('javac.exe')
    manifest = args.mc.resolve() / 'versions' / args.version / (args.version + '.json')
    profile = json.loads(manifest.read_text(encoding='utf-8-sig'))
    forge_lib = lib / 'net/minecraftforge'
    native = ROOT / 'native/build'
    extras = {k: deps / f'mixinextras-{k}-0.5.0.jar' for k in EXTRAS}
    for k, expected in EXTRAS.items():
        if digest(extras[k]) != expected:
            raise ValueError(f'Unexpected hash of {extras[k]}')
    props = dict(line.split('=', 1) for line in (PROJECT/'gradle.properties').read_text('utf-8-sig').splitlines()
                 if '=' in line and not line.lstrip().startswith('#'))
    if props['mixinextras_version'] != '0.5.0' or props['minecraft_version'] != '1.20.1':
        raise ValueError('Check local dependency versions against gradle.properties')
    cp = []
    for entry in profile['libraries']:
        if any(s in entry['name'] for s in ('linux', 'osx', 'macos', 'java-objc', ':natives-')):
            continue
        artifact = entry.get('downloads', {}).get('artifact', {}).get('path')
        if artifact:
            cp.append(lib / artifact)
    for name in ['javafmllanguage', 'fmlcore']:
        cp.append(forge_lib / name / FORGE / f'{name}-{FORGE}.jar')

    def run(*cmd):
        subprocess.run(cmd, cwd=work, check=True)

    def remap(source, dest, mapping, parents=()):
        tool = forge_lib / 'ForgeAutoRenamingTool/0.1.22/ForgeAutoRenamingTool-0.1.22-all.jar'
        run(java, '-jar', tool, '--input', source, '--output', dest, '--names', mapping,
            '--strip-sigs', '--threads', '6', '--log', work/(dest.name+'.log'),
            *(a for path in parents for a in ('--lib', path)))

    print('Preparing Mojang and SRG mappings', flush=True)
    client = lib / 'net/minecraft/client' / MCP
    run(java, '-cp', forge_lib/'srgutils/0.5.6/srgutils-0.5.6.jar',
        PROJECT/'localbuild/LocalMappings.java', client/f'client-{MCP}-mappings.txt',
        lib/f'de/oceanlabs/mcp/mcp_config/{MCP}/mcp_config-{MCP}-mappings-merged.txt', work)
    packed = work/'client.jar'
    # Patched Forge classes must take precedence over the vanilla SRG classes.
    inputs = [forge_lib/f'forge/{FORGE}/forge-{FORGE}-{kind}.jar' for kind in ('client','universal')]
    inputs.append(client/f'client-{MCP}-srg.jar')
    with ZipFile(packed,'w') as z:
        for path in inputs:
            with ZipFile(path) as src:
                for name in src.namelist():
                    if name.endswith('.class') and name not in z.NameToInfo and not name.startswith('META-INF/'):
                        z.writestr(name,src.read(name))
    named = [work/'client-named.jar']
    remap(packed, named[0], work/'reverse.tsrg')
    for filename in ('embeddium-0.3.31+mc1.20.1.jar','oculus-mc1.20.1-1.8.0.jar'):
        target = work/filename
        remap(deps/'mods'/filename, target, work/'reverse.tsrg', [packed])
        named.append(target)
    named.append(extras['common'])
    sources = sorted(p for folder in (PROJECT/'src/main/java', ROOT/'common/src/main/java')
                     for p in folder.rglob('*.java'))
    classes = work/'classes'
    classes.mkdir()
    classpath = os.pathsep.join(str(p) for p in named + cp)
    print(f'Compiling {len(sources)} Java sources', flush=True)
    run(javac,'--release','17','-encoding','UTF-8','-classpath',classpath,'-processorpath',classpath,
        '-AreobfSrgFile='+str(work/'named.srg'),'-AoutSrgFile='+str(work/'mixin.srg'),
        '-AoutRefMapFile='+str(classes/'rdna4boost.refmap.json'),'-d',classes,*sources)
    resources = PROJECT/'src/main/resources'
    dev = work/'dev.jar'
    with ZipFile(dev,'w',ZIP_DEFLATED) as z:
        z.writestr('META-INF/MANIFEST.MF','Manifest-Version: 1.0\r\nImplementation-Version: '+
                   props['mod_version']+'\r\nMixinConfigs: rdna4boost.client.mixins.json\r\n\r\n')
        for p in sorted(classes.rglob('*')):
            if p.is_file():
                z.write(p,p.relative_to(classes))
        for p in sorted(resources.rglob('*')):
            if not p.is_file():
                continue
            path = p.relative_to(resources).as_posix()
            if path in ('META-INF/mods.toml','pack.mcmeta'):
                text = p.read_text('utf-8-sig')
                for key,value in props.items():
                    text = text.replace('$'+'{'+key+'}', value)
                z.writestr(path,text)
            else:
                z.write(p,path)
        for p in sorted((ROOT/'versions/mc-1.21.1/src/client/resources/assets/rdna4boost/lang').glob('*.json')):
            z.write(p,'assets/rdna4boost/lang/'+p.name)
        z.write(native/'rdna4boost_native.dll','natives/windows-x64/rdna4boost_native.dll')
        z.write(native/'mv_compute.spv','assets/rdna4boost/shaders/mv_compute.spv')
        if args.bundle_ffx:
            for kind in ['loader','upscaler','framegeneration']:
                dll = f'amd_fidelityfx_{kind}_vk.dll'
                z.write(ROOT/'native/third_party/ffx/bin'/dll,'natives/windows-x64/'+dll)
    mapping = work/'merged.srg'
    mapping.write_bytes((work/'named.srg').read_bytes()+b'\n'+(work/'mixin.srg').read_bytes())
    output = work/('rdna4boost-'+props['mod_version']+'.jar')
    remap(dev, output, mapping, named)
    artifact = extras['forge']
    nested = 'META-INF/jarjar/'+artifact.name
    with ZipFile(output,'a',ZIP_DEFLATED) as z:
        z.write(artifact,nested)
        z.writestr('META-INF/jarjar/metadata.json', json.dumps({'jars':[dict(
            identifier=dict(group='io.github.llamalad7',artifact='mixinextras-forge'),
            version=dict(range='[0.5.0,)',artifactVersion='0.5.0'),path=nested,isObfuscated=False)]}))
    with ZipFile(output) as z:
        if z.testzip() or len(z.namelist()) != len(set(z.namelist())):
            raise ValueError('Corrupt archive or duplicate entries')
        for name in z.namelist():
            if name.endswith('.class') and (not name.startswith('com/rdna4boost/') or z.read(name)[6:8] != b'\0='):
                raise ValueError('Unexpected class '+name)
        for name in json.loads(z.read('rdna4boost.client.mixins.json'))['client']:
            z.getinfo('com/rdna4boost/mixin/client/'+name+'.class')
        refs = json.loads(z.read('rdna4boost.refmap.json'))['mappings']
        if 'm_109599_' not in str(refs) or 'm_109089_' not in str(refs):
            raise ValueError('World rendering refmap is incomplete')
    args.output.mkdir(exist_ok=True, parents=True)
    dest = args.output/output.name
    shutil.copy2(output,dest)
    print(dest, digest(dest))


if __name__ == '__main__':
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--mc', required=True, type=Path)
    parser.add_argument('--version', default=VERSION, help='Folder name for the 47.4.26 launcher profile')
    parser.add_argument('--jdk', type=Path, default=Path(os.environ.get('JDK17_HOME','C:/Program Files/Java/jdk-17')))
    parser.add_argument('--deps', type=Path, default=PROJECT/'local-deps')
    parser.add_argument('--output', type=Path, default=ROOT/'dist')
    parser.add_argument('--bundle-ffx', action='store_true')
    scratch = ROOT/'build/forge-local'
    scratch.mkdir(parents=True,exist_ok=True)
    with tempfile.TemporaryDirectory(dir=scratch) as tmp:
        build(parser.parse_args(),Path(tmp))

