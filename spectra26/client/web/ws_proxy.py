#!/usr/bin/env python3
"""
WebSocket Proxy for SPECTRA'26
Bridges the web frontend (WebSocket on port 8081) to the C server (TCP on port 8080).

The C server uses a binary framing protocol:
  [4-byte big-endian length][1-byte message type][JSON payload]

This proxy:
1. Accepts WebSocket connections from the React frontend
2. Forwards messages to the TCP backend (maintaining the binary frame format)
3. Reads responses from the backend and forwards to the WebSocket client
"""

import asyncio
import websockets
import struct
import json
import logging

# Configuration
WS_HOST = "0.0.0.0"
WS_PORT = 8081
TCP_HOST = "127.0.0.1"
TCP_PORT = 8080

logging.basicConfig(
    level=logging.INFO,
    format='[%(asctime)s] %(levelname)s: %(message)s',
    datefmt='%H:%M:%S'
)
log = logging.getLogger("ws-proxy")


class TCPBackendConnection:
    """Manages connection to the C backend server."""
    
    def __init__(self):
        self.reader = None
        self.writer = None
        self.connected = False
    
    async def connect(self):
        """Connect to the TCP backend."""
        try:
            self.reader, self.writer = await asyncio.open_connection(TCP_HOST, TCP_PORT)
            self.connected = True
            log.info(f"Connected to backend at {TCP_HOST}:{TCP_PORT}")
            return True
        except Exception as e:
            log.error(f"Failed to connect to backend: {e}")
            self.connected = False
            return False
    
    async def send(self, data: bytes):
        """Send raw bytes to the backend."""
        if not self.connected or not self.writer:
            return False
        try:
            self.writer.write(data)
            await self.writer.drain()
            return True
        except Exception as e:
            log.error(f"Send error: {e}")
            self.connected = False
            return False
    
    async def recv_frame(self):
        """Read one framed message from the backend.
        Returns (msg_type, payload_bytes) or (None, None) on error.
        """
        if not self.connected or not self.reader:
            return None, None
        
        try:
            # Read 5-byte header: 4-byte length + 1-byte type
            header = await self.reader.readexactly(5)
            payload_len = struct.unpack(">I", header[:4])[0]
            msg_type = header[4]
            
            # Read payload
            if payload_len > 0:
                payload = await self.reader.readexactly(payload_len)
            else:
                payload = b""
            
            return msg_type, payload
        except asyncio.IncompleteReadError:
            log.warning("Backend connection closed")
            self.connected = False
            return None, None
        except Exception as e:
            log.error(f"Recv error: {e}")
            self.connected = False
            return None, None
    
    async def close(self):
        """Close the backend connection."""
        if self.writer:
            self.writer.close()
            try:
                await self.writer.wait_closed()
            except Exception:
                pass
        self.connected = False


async def backend_to_ws(backend: TCPBackendConnection, ws):
    """Forward messages from backend to WebSocket."""
    while backend.connected:
        msg_type, payload = await backend.recv_frame()
        if msg_type is None:
            break
        
        # Reconstruct the frame for the WebSocket client
        frame = struct.pack(">I", len(payload)) + bytes([msg_type]) + payload
        
        try:
            await ws.send(frame)
            log.debug(f"→ WS: type=0x{msg_type:02x}, len={len(payload)}")
        except websockets.exceptions.ConnectionClosed:
            break
        except Exception as e:
            log.error(f"WS send error: {e}")
            break


async def ws_to_backend(ws, backend: TCPBackendConnection):
    """Forward messages from WebSocket to backend."""
    async for message in ws:
        if isinstance(message, bytes):
            # Forward the binary frame directly
            success = await backend.send(message)
            if not success:
                break
            
            if len(message) >= 5:
                msg_type = message[4]
                log.debug(f"← WS: type=0x{msg_type:02x}, len={len(message)-5}")


async def handle_client(ws):
    """Handle a single WebSocket client connection."""
    client_addr = ws.remote_address
    log.info(f"New WebSocket client: {client_addr}")
    
    # Connect to backend
    backend = TCPBackendConnection()
    if not await backend.connect():
        await ws.close(1011, "Backend unavailable")
        return
    
    try:
        # Run both directions concurrently
        await asyncio.gather(
            backend_to_ws(backend, ws),
            ws_to_backend(ws, backend)
        )
    except websockets.exceptions.ConnectionClosed:
        log.info(f"WebSocket client disconnected: {client_addr}")
    except Exception as e:
        log.error(f"Handler error: {e}")
    finally:
        await backend.close()
        log.info(f"Client session ended: {client_addr}")


async def main():
    """Main entry point."""
    log.info(f"Starting WebSocket proxy on ws://{WS_HOST}:{WS_PORT}")
    log.info(f"Forwarding to TCP backend at {TCP_HOST}:{TCP_PORT}")
    
    async with websockets.serve(handle_client, WS_HOST, WS_PORT):
        log.info("WebSocket proxy ready!")
        await asyncio.Future()  # Run forever


if __name__ == "__main__":
    try:
        asyncio.run(main())
    except KeyboardInterrupt:
        log.info("Proxy shutting down...")
