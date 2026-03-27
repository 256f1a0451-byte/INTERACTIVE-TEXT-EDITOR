import { useRef, useEffect, useCallback, useState } from 'react';

// Protocol message types from protocol.h
export const MSG = {
  AUTH_REQ: 0x01,
  AUTH_ACK: 0x02,
  AUTH_DENY: 0x03,
  EDIT_OP: 0x10,
  SYNC_STATE: 0x20,
  PRESENCE_BCAST: 0x30,
  CURSOR_UPDATE: 0x31,
  LOCK_REQ: 0x40,
  LOCK_ACK: 0x41,
  LOCK_DENY: 0x42,
  CHAT: 0x50,
  CHAT_BCAST: 0x51,
  RECONNECT_REQ: 0x60,
  RECONNECT_ACK: 0x61,
  ERROR: 0xff,
};

// Edit operation types
export const EDIT = {
  INSERT: 0,
  DELETE: 1,
  FORMAT: 2,
};

/**
 * Custom hook for WebSocket connection to SPECTRA server
 * Handles binary framing: [4-byte len][1-byte type][JSON payload]
 */
export function useWebSocket(url) {
  const wsRef = useRef(null);
  const [connected, setConnected] = useState(false);
  const [error, setError] = useState(null);
  const handlersRef = useRef({});

  // Register a handler for a specific message type
  const on = useCallback((msgType, handler) => {
    handlersRef.current[msgType] = handler;
  }, []);

  // Remove a handler
  const off = useCallback((msgType) => {
    delete handlersRef.current[msgType];
  }, []);

  // Send a message with binary framing
  const send = useCallback((msgType, payload) => {
    if (!wsRef.current || wsRef.current.readyState !== WebSocket.OPEN) {
      console.warn('WebSocket not connected');
      return false;
    }

    const jsonStr = JSON.stringify(payload);
    const jsonBytes = new TextEncoder().encode(jsonStr);
    const len = jsonBytes.length;

    // Create frame: 4-byte big-endian length + 1-byte type + payload
    const frame = new Uint8Array(5 + len);
    frame[0] = (len >> 24) & 0xff;
    frame[1] = (len >> 16) & 0xff;
    frame[2] = (len >> 8) & 0xff;
    frame[3] = len & 0xff;
    frame[4] = msgType;
    frame.set(jsonBytes, 5);

    wsRef.current.send(frame);
    return true;
  }, []);

  // Connect to WebSocket server
  const connect = useCallback(() => {
    if (wsRef.current) {
      wsRef.current.close();
    }

    const ws = new WebSocket(url);
    ws.binaryType = 'arraybuffer';

    ws.onopen = () => {
      console.log('[WS] Connected to', url);
      setConnected(true);
      setError(null);
    };

    ws.onclose = (e) => {
      console.log('[WS] Disconnected:', e.code, e.reason);
      setConnected(false);
    };

    ws.onerror = (e) => {
      console.error('[WS] Error:', e);
      setError('Connection failed');
    };

    ws.onmessage = (event) => {
      try {
        const data = new Uint8Array(event.data);
        if (data.length < 5) return;

        // Parse frame header
        const payloadLen = (data[0] << 24) | (data[1] << 16) | (data[2] << 8) | data[3];
        const msgType = data[4];
        
        // Handle binary sync state differently
        if (msgType === MSG.SYNC_STATE) {
          const binaryPayload = data.slice(5, 5 + payloadLen);
          const handler = handlersRef.current[msgType];
          if (handler) handler(binaryPayload);
          return;
        }

        // Parse JSON payload
        const jsonBytes = data.slice(5, 5 + payloadLen);
        const jsonStr = new TextDecoder().decode(jsonBytes);
        const payload = JSON.parse(jsonStr);

        // Dispatch to registered handler
        const handler = handlersRef.current[msgType];
        if (handler) {
          handler(payload);
        } else {
          console.log('[WS] Unhandled message type:', msgType.toString(16), payload);
        }
      } catch (err) {
        console.error('[WS] Parse error:', err);
      }
    };

    wsRef.current = ws;
  }, [url]);

  // Disconnect
  const disconnect = useCallback(() => {
    if (wsRef.current) {
      wsRef.current.close();
      wsRef.current = null;
    }
    setConnected(false);
  }, []);

  // Cleanup on unmount
  useEffect(() => {
    return () => {
      if (wsRef.current) {
        wsRef.current.close();
      }
    };
  }, []);

  return {
    connected,
    error,
    connect,
    disconnect,
    send,
    on,
    off,
  };
}
