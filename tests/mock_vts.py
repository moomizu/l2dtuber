"""Pretend VTube Studio API server (WebSocket, no external libs) for testing the snapshot button."""
import asyncio, base64, hashlib, json, struct, sys

PORT = int(sys.argv[1]) if len(sys.argv) > 1 else 8001
MODEL_FILE = sys.argv[2] if len(sys.argv) > 2 else "llny.model3.json"
STATE = json.loads(sys.argv[3]) if len(sys.argv) > 3 else {}
log = open("mock_vts.log", "a")

async def read_frame(r):
    h = await r.readexactly(2)
    op = h[0] & 15; ln = h[1] & 127; masked = h[1] & 128
    if ln == 126: ln = struct.unpack(">H", await r.readexactly(2))[0]
    elif ln == 127: ln = struct.unpack(">Q", await r.readexactly(8))[0]
    mask = await r.readexactly(4) if masked else b"\0\0\0\0"
    data = bytearray(await r.readexactly(ln))
    for i in range(len(data)): data[i] ^= mask[i % 4]
    return op, bytes(data), bool(masked)

def frame(text):
    b = text.encode(); n = len(b)
    if n < 126: hdr = bytes([0x81, n])
    elif n < 65536: hdr = bytes([0x81, 126]) + struct.pack(">H", n)
    else: hdr = bytes([0x81, 127]) + struct.pack(">Q", n)
    return hdr + b

def reply(req, mtype, data):
    return json.dumps({"apiName": "VTubeStudioPublicAPI", "apiVersion": "1.0", "timestamp": 0,
                       "requestID": req.get("requestID"), "messageType": mtype, "data": data})

async def handle(r, w):
    head = b""
    while b"\r\n\r\n" not in head: head += await r.read(1)
    key = [l.split(":", 1)[1].strip() for l in head.decode().split("\r\n") if l.lower().startswith("sec-websocket-key")][0]
    acc = base64.b64encode(hashlib.sha1((key + "258EAFA5-E914-47DA-95CA-C5AB0DC85B11").encode()).digest()).decode()
    w.write(f"HTTP/1.1 101 Switching Protocols\r\nUpgrade: websocket\r\nConnection: Upgrade\r\nSec-WebSocket-Accept: {acc}\r\n\r\n".encode())
    # an unrelated message first, like a VTS event, to check the client skips it
    w.write(frame(json.dumps({"messageType": "SomeEvent", "requestID": "x"})))
    await w.drain()
    while True:
        try: op, data, masked = await read_frame(r)
        except Exception: break
        if op == 8: break
        req = json.loads(data); t = req["messageType"]
        log.write(f"{t} masked={masked}\n"); log.flush()
        if t == "AuthenticationTokenRequest":
            await asyncio.sleep(0.5)  # user clicking Allow
            out = reply(req, "AuthenticationTokenResponse", {"authenticationToken": "tok-123"})
        elif t == "AuthenticationRequest":
            ok = req["data"]["authenticationToken"] == "tok-123"
            out = reply(req, "AuthenticationResponse", {"authenticated": ok, "reason": ""})
        elif t == "CurrentModelRequest":
            out = reply(req, "CurrentModelResponse", {"modelLoaded": True, "modelName": "llny", "modelID": STATE.get("modelID", "nope"),
                                                       "vtsModelName": "llny.vtube.json", "live2DModelName": MODEL_FILE})
        elif t == "ExpressionStateRequest":
            act = set(STATE.get("active", []))
            files = ["- -.exp3.json", "口罩.exp3.json", "外套.exp3.json", "水印.exp3.json", "眼镜.exp3.json", "脸红.exp3.json"]
            out = reply(req, "ExpressionStateResponse", {"modelLoaded": True, "expressions": [
                {"name": f[:-10], "file": f, "active": f in act} for f in files]})
        elif t == "Live2DParameterListRequest":
            params = [{"name": k, "value": v, "min": -30, "max": 30, "defaultValue": 0} for k, v in STATE.get("params", {}).items()]
            # pad with lots of params so the reply is long (tests 16-bit frame length)
            params += [{"name": f"Unused{i}", "value": 0, "min": 0, "max": 1, "defaultValue": 0} for i in range(400)]
            out = reply(req, "Live2DParameterListResponse", {"modelLoaded": True, "parameters": params})
        else:
            out = reply(req, "APIError", {"errorID": 1, "message": "unknown"})
        w.write(frame(out)); await w.drain()
    w.close()

async def main():
    srv = await asyncio.start_server(handle, "127.0.0.1", PORT)
    async with srv: await srv.serve_forever()

asyncio.run(main())
