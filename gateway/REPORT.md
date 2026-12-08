# REPORT — Network management request fails through gateway

## 1. Symptom and reproduction
The direct client-to-authorizer exchange succeeded:
    python simulator/client.py --host 127.0.0.1 --port 8583 ...
The same request through the gateway (port 8584) hung and timed out:
    python simulator/client.py --host 127.0.0.1 --port 8584 ...
The gateway logged: "Upstream response timed out or disconnected".

## 2. Evidence collected
- ss -tanp | grep -E '8583|8584' showed gateway-to-simulator sockets in
  TIME-WAIT, i.e. the simulator closed the connection, it did not stall.
- tcpdump on lo, port 8583, showed the gateway sent header 00 3e (62)
  followed by only 60 bytes of ISO payload. The length field was 2 bytes
  larger than the actual payload.
- Gateway logs confirmed the read timed out waiting for the "missing" 2 bytes.

## 3. Root cause
prepare_upstream_frame in gateway/src/session.cpp rebuilt the upstream frame as:

    const std::string_view body(message.data()+2,message.size()-2);
    return encode_frame(body,message.size());

message is the full frame including the client's 2-byte header (62 bytes),
but body is only the payload (60 bytes). encode_frame was told the payload
was 62 bytes, so the gateway wrote "00 3e" instead of "00 3c". The simulator
read 62 and waited for two bytes that never arrived, then closed.

## 4. Correction
Changed the length argument from message.size() to body.size():

    return encode_frame(body,body.size());

Minimal one-word change. No tests or simulator modified.

## 5. Verification
- Rebuilt with cmake --build gateway/build -j2.
- Client through gateway: FLOW COMPLETE after leg 2 (both legs correct).
- python tests/test_public.py gateway/build/gateway:
    PASS direct authorizer exchange
    PASS gateway-mediated exchange
- Direct baseline still passes; CTest parser tests unaffected.