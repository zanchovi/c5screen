#!/usr/bin/env python3
"""Fake Klipper API socket + Moonraker websocket/HTTP for running c5screen on a Mac.
Standard library only. Usage: python3 -I tests/fake_printer.py [--uds PATH] [--port N] [--printing FILENAME] [--dryer-auto] [--fail-print]"""
import argparse, asyncio, base64, copy, hashlib, json, os, struct, time

HERE = os.path.dirname(os.path.abspath(__file__))
FIX = os.path.join(HERE, 'fixtures')
STATE = json.load(open(os.path.join(FIX, 'status.json')))
FILES = json.load(open(os.path.join(FIX, 'files.json')))
THUMB = open(os.path.join(FIX, 'thumb.png'), 'rb').read()
clients = []          # (writer, kind, template)
FAIL_PRINT = False    # --fail-print: printer.print.start returns an error

def log(*a): print(time.strftime('%H:%M:%S'), *a, flush=True)

def deep_merge(dst, src):
    for k, v in src.items():
        if isinstance(v, dict) and isinstance(dst.get(k), dict): deep_merge(dst[k], v)
        else: dst[k] = copy.deepcopy(v)

def push_status(delta):
    deep_merge(STATE, delta)
    for w, kind, tmpl in list(clients):
        if kind == 'ws':
            try: w.write(ws_frame(json.dumps({'jsonrpc': '2.0', 'method': 'notify_status_update',
                                              'params': [delta, time.monotonic()]})))
            except Exception: clients.remove((w, kind, tmpl))
            continue
        if kind != 'status': continue
        msg = dict(tmpl); msg['params'] = {'eventtime': time.monotonic(), 'status': delta}
        try: w.write(json.dumps(msg).encode() + b'\x03')
        except Exception: clients.remove((w, kind, tmpl))

def push_gcode(line):
    for w, kind, tmpl in list(clients):
        if kind == 'ws':
            w.write(ws_frame(json.dumps({'jsonrpc': '2.0', 'method': 'notify_gcode_response', 'params': [line]})))
            continue
        if kind != 'gcode': continue
        msg = dict(tmpl); msg['params'] = {'response': line}
        w.write(json.dumps(msg).encode() + b'\x03')

def run_gcode(script):
    log('GCODE', script)
    s = script.strip().upper()
    if s.startswith('FAIL'): raise ValueError('Fake failure for ' + script)
    if s == 'PAUSE': push_status({'print_stats': {'state': 'paused'}})
    elif s == 'RESUME': push_status({'print_stats': {'state': 'printing'}})
    elif s == 'CANCEL_PRINT': push_status({'print_stats': {'state': 'cancelled'}, 'virtual_sdcard': {'progress': 0}})
    elif s.startswith('G28'): push_status({'toolhead': {'homed_axes': 'xyz'}})
    elif s.startswith('SET_HEATER_TEMPERATURE'):
        args = dict(a.split('=', 1) for a in script.split()[1:] if '=' in a)
        name = args.get('HEATER', 'extruder')
        if name == 'chamber_heater': name = 'heater_generic chamber_heater'
        push_status({name: {'target': float(args.get('TARGET', 0))}})
    elif s.startswith('C5_LOAD_FILAMENT'):
        for line in ['// action:prompt_begin Filament loaded?',
                     '// action:prompt_text Did filament come out of the nozzle?',
                     '// action:prompt_button No, purge again|RESPOND MSG=again|warning',
                     '// action:prompt_footer_button Yes|RESPOND MSG=done|primary',
                     '// action:prompt_show']:
            push_gcode(line)
    elif s.startswith('RESPOND'):
        push_gcode('// action:prompt_end')

async def klipper_client(reader, writer):
    log('klipper client connected')
    buf = b''
    try:
        while True:
            data = await reader.read(65536)
            if not data: break
            buf += data
            while b'\x03' in buf:
                raw, buf = buf.split(b'\x03', 1)
                req = json.loads(raw)
                rid, method, params = req.get('id'), req.get('method'), req.get('params') or {}
                resp = {'id': rid}
                try:
                    if method == 'info':
                        resp['result'] = {'state': STATE['webhooks']['state'], 'software_version': 'fake-kalico'}
                    elif method == 'objects/list':
                        resp['result'] = {'objects': list(STATE.keys()) + ['configfile', 'gcode_macro FOO']}
                    elif method in ('objects/subscribe', 'objects/query'):
                        names = (params.get('objects') or {}).keys()
                        resp['result'] = {'eventtime': time.monotonic(),
                                          'status': {n: copy.deepcopy(STATE[n]) for n in names if n in STATE}}
                        if method == 'objects/subscribe':
                            clients.append((writer, 'status', params.get('response_template', {})))
                    elif method == 'gcode/subscribe_output':
                        clients.append((writer, 'gcode', params.get('response_template', {})))
                        resp['result'] = {}
                    elif method == 'gcode/script':
                        run_gcode(params.get('script', '')); resp['result'] = {}
                    elif method in ('gcode/restart', 'gcode/firmware_restart'):
                        push_status({'webhooks': {'state': 'ready', 'state_message': 'Printer is ready'}})
                        resp['result'] = {}
                    elif method == 'emergency_stop':
                        push_status({'webhooks': {'state': 'shutdown', 'state_message': 'Shutdown due to webhooks request'}})
                        resp['result'] = {}
                    else:
                        resp['error'] = {'error': 'WebRequestError', 'message': 'unknown method ' + str(method)}
                except ValueError as e:
                    resp['error'] = {'error': 'WebRequestError', 'message': str(e)}
                writer.write(json.dumps(resp).encode() + b'\x03')
            await writer.drain()
    finally:
        for c in [c for c in clients if c[0] is writer]: clients.remove(c)
        writer.close()
        log('klipper client gone')

async def ticker():
    t = 0
    while True:
        await asyncio.sleep(1); t += 1
        delta = {}
        for n in ('extruder', 'extruder1', 'extruder2', 'extruder3', 'heater_bed', 'heater_generic chamber_heater'):
            h = STATE[n]; cur, tgt = h['temperature'], h['target']
            goal = tgt if tgt > 0 else 24.0
            delta[n] = {'temperature': round(cur + (goal - cur) * 0.15, 2), 'power': 0.5 if tgt > cur else 0.0}
        if STATE['print_stats']['state'] == 'printing':
            p = min(1.0, STATE['virtual_sdcard']['progress'] + 0.002)
            delta['virtual_sdcard'] = {'progress': p}
            delta['print_stats'] = {'print_duration': STATE['print_stats']['print_duration'] + 1}
            if p >= 1.0: delta['print_stats']['state'] = 'complete'
        push_status(delta)

def ws_frame(text):
    data = text.encode(); n = len(data)
    head = bytes([0x81]) + (bytes([n]) if n < 126 else bytes([126]) + struct.pack('>H', n) if n < 65536
                            else bytes([127]) + struct.pack('>Q', n))
    return head + data

async def read_ws_frame(reader):
    b0, b1 = await reader.readexactly(2)
    n = b1 & 0x7f
    if n == 126: n = struct.unpack('>H', await reader.readexactly(2))[0]
    elif n == 127: n = struct.unpack('>Q', await reader.readexactly(8))[0]
    mask = await reader.readexactly(4) if b1 & 0x80 else b'\0\0\0\0'
    data = bytes(c ^ mask[i % 4] for i, c in enumerate(await reader.readexactly(n)))
    return b0 & 0x0f, data

def rpc(method, params, writer=None):
    # Klipper API through Moonraker (what c5screen uses when the host is not local)
    if method == 'printer.info':
        return {'state': STATE['webhooks']['state'], 'state_message': 'Printer is ready', 'software_version': 'fake-kalico'}
    if method == 'printer.objects.list': return {'objects': list(STATE.keys()) + ['configfile', 'gcode_macro FOO']}
    if method == 'printer.objects.subscribe':
        names = (params.get('objects') or {}).keys()
        if writer is not None and not any(c[0] is writer for c in clients): clients.append((writer, 'ws', {}))
        return {'eventtime': time.monotonic(), 'status': {n: copy.deepcopy(STATE[n]) for n in names if n in STATE}}
    if method == 'printer.gcode.script':
        try: run_gcode(params.get('script', ''))
        except ValueError as e: raise KeyError(str(e))
        return 'ok'
    if method in ('printer.restart', 'printer.firmware_restart'):
        push_status({'webhooks': {'state': 'ready', 'state_message': 'Printer is ready'}}); return 'ok'
    if method == 'printer.emergency_stop':
        push_status({'webhooks': {'state': 'shutdown', 'state_message': 'Shutdown due to webhooks request'}}); return 'ok'
    if method == 'server.info': return {'klippy_state': STATE['webhooks']['state']}
    if method == 'server.files.get_directory':
        path = params.get('path', 'gcodes')
        if path.rstrip('/') == 'gcodes': return {'dirs': FILES['dirs'], 'files': FILES['files']}
        return {'dirs': [], 'files': []}
    if method == 'server.files.metadata':
        md = FILES['metadata'].get(params.get('filename'))
        if md is None: raise KeyError('Metadata not available for ' + str(params.get('filename')))
        return dict(md, filename=params.get('filename'))
    if method == 'server.history.list':
        jobs = []
        for i, (fn, st, dur) in enumerate([('Benchy PLA.gcode', 'completed', 3700.0), ('two color box.gcode', 'cancelled', 410.0),
                                           ('calibration/cube.gcode', 'error', 95.0)]):
            jobs.append({'job_id': '%06d' % i, 'filename': fn, 'status': st, 'print_duration': dur, 'total_duration': dur + 60,
                         'start_time': 1765450000.0 + i * 86400, 'end_time': 1765450000.0 + i * 86400 + dur,
                         'metadata': FILES['metadata'].get(fn, {})})
        return {'count': len(jobs), 'jobs': jobs[:int(params.get('limit', 50))]}
    if method == 'printer.print.start':
        if FAIL_PRINT: raise KeyError('Fake failure: cannot start ' + str(params.get('filename')))
        push_status({'print_stats': {'state': 'printing', 'filename': params.get('filename'), 'print_duration': 0},
                     'virtual_sdcard': {'progress': 0.0}})
        return 'ok'
    raise KeyError('Method not found: ' + method)

async def http_client(reader, writer):
    try:
        head = await reader.readuntil(b'\r\n\r\n')
        line = head.split(b'\r\n', 1)[0].decode()
        path = line.split(' ')[1]
        if b'Upgrade: websocket' in head:
            key = [l.split(b': ', 1)[1] for l in head.split(b'\r\n') if l.lower().startswith(b'sec-websocket-key')][0]
            acc = base64.b64encode(hashlib.sha1(key + b'258EAFA5-E914-47DA-95CA-C5AB0DC85B11').digest())
            writer.write(b'HTTP/1.1 101 Switching Protocols\r\nUpgrade: websocket\r\nConnection: Upgrade\r\n'
                         b'Sec-WebSocket-Accept: ' + acc + b'\r\n\r\n')
            log('moonraker ws connected')
            while True:
                op, data = await read_ws_frame(reader)
                if op == 8: break
                if op != 1: continue
                req = json.loads(data)
                log('RPC', req.get('method'), req.get('params'))
                try: resp = {'jsonrpc': '2.0', 'id': req.get('id'), 'result': rpc(req['method'], req.get('params') or {}, writer)}
                except KeyError as e: resp = {'jsonrpc': '2.0', 'id': req.get('id'), 'error': {'code': 404, 'message': str(e)}}
                writer.write(ws_frame(json.dumps(resp)))
                await writer.drain()
        elif path.startswith('/server/files/gcodes/') and path.endswith('.png'):
            writer.write(b'HTTP/1.1 200 OK\r\nContent-Type: image/png\r\nContent-Length: %d\r\n\r\n' % len(THUMB) + THUMB)
        else:
            writer.write(b'HTTP/1.1 404 Not Found\r\nContent-Length: 0\r\n\r\n')
        await writer.drain()
    except (asyncio.IncompleteReadError, ConnectionError):
        pass
    finally:
        writer.close()

async def main():
    ap = argparse.ArgumentParser()
    ap.add_argument('--uds', default='/tmp/c5screen-fake-uds')
    ap.add_argument('--port', type=int, default=7126)
    ap.add_argument('--printing', metavar='FILENAME', help='start in the printing state with this file')
    ap.add_argument('--dryer-auto', action='store_true', help='chamber A reports auto_start/auto_stop/fan')
    ap.add_argument('--fail-print', action='store_true', help='printer.print.start returns an error')
    a = ap.parse_args()
    global FAIL_PRINT
    FAIL_PRINT = a.fail_print
    if a.dryer_auto:
        push_status({'creator5_dryer': {'chambers': {'A': {'auto_start': 40, 'auto_stop': 25, 'fan': False}}}})
    if a.printing:
        push_status({'print_stats': {'state': 'printing', 'filename': a.printing, 'print_duration': 600},
                     'virtual_sdcard': {'progress': 0.25}})
    if os.path.exists(a.uds): os.unlink(a.uds)
    k = await asyncio.start_unix_server(klipper_client, path=a.uds)
    h = await asyncio.start_server(http_client, '127.0.0.1', a.port)
    log('fake printer: klipper', a.uds, 'moonraker 127.0.0.1:%d' % a.port)
    asyncio.create_task(ticker())
    async with k, h:
        await asyncio.gather(k.serve_forever(), h.serve_forever())

if __name__ == '__main__':
    asyncio.run(main())
