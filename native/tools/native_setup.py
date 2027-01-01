"""What every start of the native build needs: the files in its data root and its environment.

build.py makes the files in local/ (or where MK8_NATIVE_LOCAL says); play.pyw adds the player's settings to these."""
import json, os, shutil
from pathlib import Path
W = Path(__file__).resolve().parents[1]
LOCAL = Path(os.environ.get('MK8_NATIVE_LOCAL') or W / 'local').resolve()


def stage(rt, save=None):
    """Fill the data root `rt`. Files already there are replaced; a save is only touched when one is given."""
    for d in ('user/save', 'user/device-save', 'inputs'): (rt / d).mkdir(parents=True, exist_ok=True)
    if save: shutil.copy2(save, rt / 'user/save/userdata.dat')
    shutil.copytree(LOCAL / 'analysis', rt / 'analysis', dirs_exist_ok=True)
    shutil.copytree(LOCAL / 'shaders', rt / 'spirv', dirs_exist_ok=True)
    made = json.loads((LOCAL / 'inputs/inputs.json').read_text(encoding='utf-8'))
    for name, _ in made['files'].values(): shutil.copy2(LOCAL / 'inputs' / name, rt / 'inputs')
    shutil.copy2(LOCAL / 'inputs/inputs.json', rt / 'inputs')


def environment(rt, log, players):
    made = json.loads((rt / 'inputs/inputs.json').read_text(encoding='utf-8')); warm = rt.parent / 'pipeline-cache'
    (warm / 'driver').mkdir(parents=True, exist_ok=True)  # what the graphics driver compiled: deleting it makes the next races stutter once
    if not Path(made['romfs']).is_file(): raise FileNotFoundError(f'{made["romfs"]} is gone: put your RomFS back, or run build.py with its new place')
    env = {k: v for k, v in os.environ.items() if not k.startswith(('NX_', 'MK8_'))}
    for key, (name, digest) in made['files'].items():
        env[key + ('_IMAGE' if key == 'NX_MII_ROMFS' else '')] = str(rt / 'inputs' / name); env[key + '_SHA256'] = digest
    env.update(NX_DATA_ROOT=str(rt), NX_ROMFS_IMAGE=made['romfs'], NX_LOG=str(log), NX_POWER_PROFILE='0', NX_MEM_LIMIT_GB='8', NX_NVN_REAL='1',
        NX_TEXTURE_POOL_INDEX='1', NX_ASYNC_GPU='0', NX_PIPELINED='2', NX_SUBMIT_CHUNK_DRAWS='600', NX_GPU_TIME_SCALE='16', NX_COUNTER_DEFER='1',
        NX_PARALLEL_REPLAY='2', NX_PIPELINE_CACHE_DIR=str(warm), NX_NATIVE_THREAD_PRIORITY='1', NX_PIPELINE_RECIPES='1', NX_BUFFERED_LOG='1',
        NX_LOG_STDERR='0', NX_DISPLAY_HZ='60', NX_TEXTURE_SNAPSHOT_DESCRIPTOR_INDEX='1', NX_TEXTURE_PROPERTY_CACHE='1',
        NX_TEXTURE_IDENTITY_SHARED_CACHE='1', NX_UPLOAD_DEDUP_ARENA='1', NX_PLAYERS=str(players), AMD_SHADER_DISK_CACHE_PATH=str(warm / 'driver'))
    return env
