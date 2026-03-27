import { createContext, useContext, useState, useCallback, useEffect, useRef } from 'react';
import { useWebSocket, MSG, EDIT } from '../hooks/useWebSocket';

const EditorContext = createContext(null);

const WS_URL = 'ws://localhost:8081';

// User colors for presence (vivid pastels)
const USER_COLORS = [
  { bg: 'bg-pink-400', text: 'text-pink-600', hex: '#f472b6' },
  { bg: 'bg-violet-400', text: 'text-violet-600', hex: '#a78bfa' },
  { bg: 'bg-blue-400', text: 'text-blue-600', hex: '#60a5fa' },
  { bg: 'bg-cyan-400', text: 'text-cyan-600', hex: '#22d3ee' },
  { bg: 'bg-emerald-400', text: 'text-emerald-600', hex: '#34d399' },
  { bg: 'bg-amber-400', text: 'text-amber-600', hex: '#fbbf24' },
  { bg: 'bg-orange-400', text: 'text-orange-600', hex: '#fb923c' },
  { bg: 'bg-rose-400', text: 'text-rose-600', hex: '#fb7185' },
];

export function EditorProvider({ children }) {
  const ws = useWebSocket(WS_URL);
  
  // Authentication state
  const [isAuthenticated, setIsAuthenticated] = useState(false);
  const [currentUser, setCurrentUser] = useState(null);
  const [authError, setAuthError] = useState(null);

  // Document state
  const [documentContent, setDocumentContent] = useState('');
  const [lamportTs, setLamportTs] = useState(0);

  // Presence state
  const [users, setUsers] = useState([]);

  // Chat state
  const [chatMessages, setChatMessages] = useState([]);

  // Cursor debounce ref
  const cursorDebounceRef = useRef(null);

  // Get color for a user
  const getUserColor = useCallback((colorId) => {
    return USER_COLORS[(colorId - 1) % USER_COLORS.length];
  }, []);

  // Handle authentication
  const login = useCallback((username) => {
    if (!ws.connected) {
      ws.connect();
    }
    
    // Wait for connection then send auth
    const checkAndAuth = setInterval(() => {
      if (ws.connected) {
        clearInterval(checkAndAuth);
        ws.send(MSG.AUTH_REQ, {
          username: username,
          password_hash: 'web_user', // No password needed per spec
        });
      }
    }, 100);

    // Timeout after 5 seconds
    setTimeout(() => {
      clearInterval(checkAndAuth);
      if (!isAuthenticated) {
        setAuthError('Connection timeout');
      }
    }, 5000);
  }, [ws, isAuthenticated]);

  // Logout
  const logout = useCallback(() => {
    ws.disconnect();
    setIsAuthenticated(false);
    setCurrentUser(null);
    setDocumentContent('');
    setUsers([]);
    setChatMessages([]);
  }, [ws]);

  // Send edit operation
  const sendEdit = useCallback((type, pos, text = '', textLen = 0) => {
    if (!isAuthenticated || !currentUser) return;

    const op = {
      type,
      pos,
      text,
      text_len: type === EDIT.DELETE ? textLen : text.length,
      lamport_ts: 0, // Server will assign
      token: currentUser.token,
    };

    ws.send(MSG.EDIT_OP, op);
  }, [ws, isAuthenticated, currentUser]);

  // Send cursor update (debounced)
  const sendCursorUpdate = useCallback((cursorPos) => {
    if (!isAuthenticated) return;

    // Debounce cursor updates to max 50ms
    if (cursorDebounceRef.current) {
      clearTimeout(cursorDebounceRef.current);
    }

    cursorDebounceRef.current = setTimeout(() => {
      ws.send(MSG.CURSOR_UPDATE, { cursor: cursorPos });
    }, 50);
  }, [ws, isAuthenticated]);

  // Trigger presence update on activity
  const triggerPresence = useCallback((cursorPos) => {
    sendCursorUpdate(cursorPos);
  }, [sendCursorUpdate]);

  // Send chat message
  const sendChat = useCallback((message) => {
    if (!isAuthenticated || !currentUser) return;

    const chatPayload = {
      username: currentUser.username,
      message,
      timestamp: Date.now(),
    };

    ws.send(MSG.CHAT, chatPayload);
    
    // Add to local chat immediately
    setChatMessages(prev => [...prev.slice(-99), {
      ...chatPayload,
      isOwn: true,
    }]);
  }, [ws, isAuthenticated, currentUser]);

  // Set up message handlers
  useEffect(() => {
    // Auth success
    ws.on(MSG.AUTH_ACK, (data) => {
      console.log('[AUTH] Success:', data);
      setIsAuthenticated(true);
      setAuthError(null);
      setCurrentUser({
        username: data.username,
        token: data.token,
        role: data.role,
        colorId: data.color_id,
        color: getUserColor(data.color_id),
      });
    });

    // Auth failure
    ws.on(MSG.AUTH_DENY, (data) => {
      console.log('[AUTH] Denied:', data);
      setAuthError(data.error || 'Authentication failed');
      setIsAuthenticated(false);
    });

    // Document sync (binary)
    ws.on(MSG.SYNC_STATE, (binaryData) => {
      // Decode binary as UTF-8 text
      const text = new TextDecoder().decode(binaryData);
      console.log('[SYNC] Document received, length:', text.length);
      setDocumentContent(text);
    });

    // Edit operations from server
    ws.on(MSG.EDIT_OP, (op) => {
      console.log('[EDIT] Received op:', op);
      setLamportTs(prev => Math.max(prev, op.lamport_ts || 0));
      
      setDocumentContent(prev => {
        if (op.type === EDIT.INSERT) {
          return prev.slice(0, op.pos) + op.text + prev.slice(op.pos);
        } else if (op.type === EDIT.DELETE) {
          return prev.slice(0, op.pos) + prev.slice(op.pos + op.text_len);
        }
        return prev;
      });
    });

    // Presence broadcast
    ws.on(MSG.PRESENCE_BCAST, (data) => {
      if (data.users) {
        setUsers(data.users.map(u => ({
          ...u,
          color: getUserColor(u.color),
        })));
      }
    });

    // Chat broadcast
    ws.on(MSG.CHAT_BCAST, (data) => {
      setChatMessages(prev => [...prev.slice(-99), {
        username: data.username,
        message: data.message,
        timestamp: data.timestamp,
        isOwn: currentUser?.username === data.username,
      }]);
    });

    // Also handle MSG.CHAT for broadcast messages
    ws.on(MSG.CHAT, (data) => {
      if (data.username !== currentUser?.username) {
        setChatMessages(prev => [...prev.slice(-99), {
          username: data.username,
          message: data.message,
          timestamp: data.timestamp,
          isOwn: false,
        }]);
      }
    });

    // Error handling
    ws.on(MSG.ERROR, (data) => {
      console.error('[ERROR]', data);
    });

    return () => {
      ws.off(MSG.AUTH_ACK);
      ws.off(MSG.AUTH_DENY);
      ws.off(MSG.SYNC_STATE);
      ws.off(MSG.EDIT_OP);
      ws.off(MSG.PRESENCE_BCAST);
      ws.off(MSG.CHAT_BCAST);
      ws.off(MSG.CHAT);
      ws.off(MSG.ERROR);
    };
  }, [ws, getUserColor, currentUser]);

  const value = {
    // Connection
    connected: ws.connected,
    connect: ws.connect,
    
    // Auth
    isAuthenticated,
    currentUser,
    authError,
    login,
    logout,
    
    // Document
    documentContent,
    setDocumentContent,
    sendEdit,
    lamportTs,
    
    // Presence
    users,
    sendCursorUpdate,
    triggerPresence,
    getUserColor,
    
    // Chat
    chatMessages,
    sendChat,
  };

  return (
    <EditorContext.Provider value={value}>
      {children}
    </EditorContext.Provider>
  );
}

export function useEditor() {
  const context = useContext(EditorContext);
  if (!context) {
    throw new Error('useEditor must be used within EditorProvider');
  }
  return context;
}
