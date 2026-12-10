#!/usr/bin/env python3
"""Bounded read-only attribution of two declared signature conflicts.

Does not install, disable, repair, scan for, or execute any hook. Module/range
membership and byte resemblance are evidence, never proof of the installing actor.
"""
import argparse
import ctypes
from ctypes import wintypes
import hashlib
import json
from pathlib import Path
import struct
import sys
import time

import collect_game_signatures as sample

QUERY_READ_RIGHTS = 0x0410  # PROCESS_QUERY_INFORMATION | PROCESS_VM_READ
SEEDS = {"application_consume": 0, "raw_receive_call": 3}
MAX_HOPS = 3
TARGET_BYTES = 256


def direct_branch(data, address, offset=0):
    """Only decode a complete E9 or inline FF25 at the declared instruction."""
    if not isinstance(data, bytes) or not 0 <= offset < len(data):
        return None
    if data[offset] == 0xE9 and len(data) >= offset + 5:
        target = address + offset + 5 + struct.unpack_from('<i', data, offset + 1)[0]
        kind = 'E9_rel32'
    elif data[offset:offset+2] == b'\xff\x25' and len(data) >= offset + 6:
        literal = offset + 6 + struct.unpack_from('<i', data, offset + 2)[0]
        if literal < 0 or literal + 8 > len(data):
            return None  # No arbitrary pointer reads beyond the bounded sample.
        target = struct.unpack_from('<Q', data, literal)[0]
        kind = 'FF25_inline_pointer'
    else:
        return None
    if not 0 < target < (1 << 64):
        return None
    return {'kind': kind, 'instruction_address': address + offset, 'target': target}


def module_at(address, modules):
    matches = [m for m in modules if m['base'] <= address < m['base'] + m['size']]
    if len(matches) != 1:
        return None
    m = matches[0]
    return {**m, 'offset': address - m['base']}


def walk_target(api, target, modules):
    nodes, seen = [], set()
    for _ in range(MAX_HOPS):
        if target in seen:
            nodes.append({'address': target, 'status': 'cycle'})
            break
        seen.add(target)
        region = api.region(target)
        node = {'address': target, 'region': region, 'module': module_at(target, modules)}
        nodes.append(node)
        start, size = region['base'], region['size']
        if not (0 <= start <= target < start + size < (1 << 64)):
            node['status'] = 'invalid_region'; break
        if region['state'] != 0x1000 or region['protect'] & (0x100 | 0x01):
            node['status'] = 'not_readable'; break
        length = min(TARGET_BYTES, start + size - target)
        first = api.read(target, length)
        time.sleep(sample.SAMPLE_INTERVAL_SECONDS)
        second = api.read(target, length)
        complete = all(x.get('complete') is True and type(x.get('data')) is bytes and
                       len(x['data']) == length for x in (first, second))
        node['length'] = length
        node['stable'] = bool(complete and first['data'] == second['data'])
        node['observed_hex'] = second['data'].hex() if complete else None
        node['status'] = 'stable' if node['stable'] else ('unstable' if complete else 'read_failed')
        if not node['stable']:
            break
        branch = direct_branch(second['data'], target)
        node['entry_branch'] = branch
        if not branch:
            break
        target = branch['target']
    if len(nodes) == MAX_HOPS and nodes[-1].get('entry_branch'):
        nodes[-1]['trace_limit_reached'] = True
    return nodes


class OriginApi(sample.NativeApi):
    def __init__(self):
        super().__init__()

        class Region(ctypes.Structure):
            _fields_ = [('BaseAddress', ctypes.c_void_p), ('AllocationBase', ctypes.c_void_p),
                        ('AllocationProtect', wintypes.DWORD), ('PartitionId', wintypes.WORD),
                        ('RegionSize', ctypes.c_size_t), ('State', wintypes.DWORD),
                        ('Protect', wintypes.DWORD), ('Type', wintypes.DWORD)]
        sample.require(ctypes.sizeof(Region) == 48, 'host_layout', 'Requires Windows x64 region layout')
        self.Region = Region
        self.kernel.VirtualQueryEx.argtypes = (wintypes.HANDLE, ctypes.c_void_p,
                                               ctypes.POINTER(Region), ctypes.c_size_t)
        self.kernel.VirtualQueryEx.restype = ctypes.c_size_t

    def open_origin(self, pid):
        self.handle = self.kernel.OpenProcess(QUERY_READ_RIGHTS, False, pid)
        if not self.handle:
            raise self.failed('open_origin_failed', 'OpenProcess query/read')

    def region(self, address):
        value = self.Region()
        n = self.kernel.VirtualQueryEx(self.handle, ctypes.c_void_p(address),
                                       ctypes.byref(value), ctypes.sizeof(value))
        if n != ctypes.sizeof(value):
            raise self.failed('region_query_failed', 'VirtualQueryEx')
        return {'base': int(value.BaseAddress or 0), 'allocation_base': int(value.AllocationBase or 0),
                'size': value.RegionSize, 'state': value.State, 'protect': value.Protect,
                'allocation_protect': value.AllocationProtect, 'type': value.Type,
                'type_name': {0x20000:'MEM_PRIVATE',0x40000:'MEM_MAPPED',0x1000000:'MEM_IMAGE'}.get(value.Type,'OTHER')}

    def modules(self, pid):
        handle = self.kernel.CreateToolhelp32Snapshot(0x18, pid)
        if handle == ctypes.c_void_p(-1).value:
            raise self.failed('module_snapshot_failed', 'CreateToolhelp32Snapshot')
        result = []
        try:
            entry = self.ModuleEntry(); entry.dwSize = ctypes.sizeof(entry)
            if not self.kernel.Module32FirstW(handle, ctypes.byref(entry)):
                raise self.failed('module_snapshot_failed', 'Module32FirstW')
            while True:
                sample.require(len(result) < 512, 'module_limit', 'Module count exceeds bounded inventory')
                result.append({'name':entry.szModule,'path':entry.szExePath,
                               'base':int(entry.modBaseAddr or 0),'size':entry.modBaseSize})
                if not self.kernel.Module32NextW(handle, ctypes.byref(entry)):
                    if ctypes.get_last_error() != 18:
                        raise self.failed('module_snapshot_failed','Module32NextW')
                    return result
        finally:
            self.kernel.CloseHandle(handle)


def inspect(prepared, pid, baseline, api):
    report = {'format':1,'started_utc':sample.utc_now(),'pid':pid,
              'read_only':True,'process_access':'0x0410','game_memory_written':False,
              'game_paused':False,'remote_functions_called':False,
              'live_installation_tested':False,'live_protection_verified':False,
              'installation_ready':False,'identity_validated':False,'errors':[], 'seeds':[],
              'scope':'Two fixed seeds, 64 bytes each; at most 3 target nodes per seed, 256 bytes per node, each read twice. No scanning or changes.',
              'manifest_sha256':prepared['manifest_sha256'],'game_disk_sha256':prepared['image_sha256'],
              'image_path':str(prepared['image_path']),
              'limits':'Allocation type/module range and byte resemblance do not identify the writer. No call paths are executed.'}
    try:
        api.open_origin(pid)
        path = sample.canonical_game_file(api.query_image())
        sample.require(sample.same_canonical_path(path,prepared['image_path']), 'path_changed','Selected image path differs')
        before = api.process_state(); sample.verify_running(before,baseline['start_filetime'])
        sample.require(pid == baseline['pid'] and prepared['image_sha256'] == baseline['game_disk_sha256'] and
                       prepared['manifest_sha256'] == baseline['manifest_sha256'], 'baseline_changed','Baseline identity differs')
        for prior_path in (baseline['image_path'], baseline['game']['path']):
            sample.require(sample.same_canonical_path(sample.canonical_game_file(prior_path),prepared['image_path']),
                           'baseline_path_changed','Baseline image path differs')
        module = api.main_module(pid, prepared['image_path'])
        sample.require(module['base'] == baseline['game']['base'] and module['size'] == prepared['manifest']['image_size'],
                       'module_changed','Selected module range differs')
        header = api.read(module['base'],sample.HEADER_LIMIT)
        sample.require(header['complete'] and len(header['data']) == sample.HEADER_LIMIT, 'header_failed','Header read incomplete')
        identity = sample.loaded_identity(header['data'])
        sample.require(identity['timestamp'] == prepared['manifest']['timestamp'] and identity['image_size'] == module['size'],
                       'loaded_identity_changed','Loaded image build differs')
        report.update(start_filetime=before['start_filetime'], game=module, loaded_header=identity)
        modules = api.modules(pid)
        report['module_inventory_count'] = len(modules)
        # Retain only target owners and the two explicitly relevant DLL names.
        report['relevant_loaded_modules'] = [m for m in modules if m['name'].casefold() in ('dinput8.dll','rf.dll')]
        for name, offset in SEEDS.items():
            rva, expected = prepared['signatures'][name]
            address = module['base'] + rva
            sample.require(rva + 64 <= module['size'], 'seed_bounds','Fixed seed range exceeds image')
            first = api.read(address,64)
            sample.require(first['complete'] and len(first['data']) == 64,'seed_read_failed','Seed read incomplete')
            row = {'name':name,'rva':rva,'address':address,'branch_offset':offset,
                   'first_observed_hex':first['data'].hex(),'expected_prefix_hex':expected.hex(),
                   'prefix_matches_manifest':first['data'][:len(expected)] == expected}
            report['seeds'].append(row)
            branch = direct_branch(first['data'],address,offset)
            row['branch'] = branch
            row['targets'] = walk_target(api,branch['target'],modules) if branch and not row['prefix_matches_manifest'] else []
            time.sleep(sample.SAMPLE_INTERVAL_SECONDS)
            second = api.read(address,64)
            row['stable'] = bool(second['complete'] and len(second['data']) == 64 and second['data'] == first['data'])
            row['final_observed_hex'] = second['data'].hex() if second['complete'] else None
        after = api.process_state(); sample.verify_running(after,before['start_filetime'])
        sample.require(sample.same_canonical_path(sample.canonical_game_file(api.query_image()),prepared['image_path']),
                       'path_changed','Selected image path changed')
        report['identity_validated'] = True
        report['stable'] = all(row['stable'] and all(n.get('stable',False) for n in row['targets']) for row in report['seeds'])
        report['trace_limit_reached'] = any(n.get('trace_limit_reached',False) for row in report['seeds'] for n in row['targets'])
        owners = {m['path'] for m in report['relevant_loaded_modules']}
        for row in report['seeds']:
            owners.update(n['module']['path'] for n in row['targets'] if n.get('module'))
        report['module_file_identities'] = []
        for path in sorted(owners):
            try:
                data = sample.offline.read_bounded(Path(path),sample.offline.MAX_IMAGE_BYTES)
                report['module_file_identities'].append({'path':path,'sha256':hashlib.sha256(data).hexdigest(),'bytes':len(data)})
            except (OSError,ValueError) as error:
                report['module_file_identities'].append({'path':path,'error':str(error)})
    except (sample.CollectionError,OSError,ValueError,KeyError,TypeError,struct.error) as error:
        report['errors'].append({'code':getattr(error,'code','input_or_api_error'),'message':str(error)})
    finally:
        api.close()
        report['finished_utc'] = sample.utc_now()
    return report


def main(argv=None):
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--pid',type=int,required=True)
    for option in ('manifest','image','baseline','report'):
        parser.add_argument('--'+option,type=Path,required=True)
    args = parser.parse_args(argv)
    try:
        sample.offline.integer(args.pid,'explicit PID',1)
        sample.validate_report_path(args.report,(args.manifest,args.image,args.baseline))
        prepared = sample.prepare(args.manifest,args.image)
        baseline,_ = sample.offline.load_json(args.baseline)
        report = inspect(prepared,args.pid,baseline,OriginApi())
        with args.report.open('x',encoding='utf-8',newline='\n') as stream:
            json.dump(report,stream,ensure_ascii=False,indent=2,allow_nan=False); stream.write('\n')
        print('Bounded read-only origin report written; installing actor remains evidence-dependent.')
        return 3 if report['errors'] else (0 if report.get('stable') else 1)
    except (OSError,ValueError,KeyError,TypeError,RuntimeError) as error:
        print(str(error),file=sys.stderr); return 2


if __name__ == '__main__':
    raise SystemExit(main())
