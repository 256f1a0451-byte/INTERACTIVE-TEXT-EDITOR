import { useRef, useEffect, useCallback, useState, useMemo } from 'react';
import { motion } from 'framer-motion';
import { Type, Hash, AlignLeft, LogOut, Wifi, WifiOff } from 'lucide-react';
import { useEditor } from '../context/EditorContext';
import { EDIT } from '../hooks/useWebSocket';

export default function Editor() {
  const {
    documentContent,
    setDocumentContent,
    sendEdit,
    triggerPresence,
    users,
    currentUser,
    connected,
    logout,
    getUserColor,
  } = useEditor();

  const textareaRef = useRef(null);
  const [localContent, setLocalContent] = useState('');
  const [cursorPos, setCursorPos] = useState(0);
  const isComposingRef = useRef(false);
  const lastSyncRef = useRef('');

  // Sync document content from server
  useEffect(() => {
    if (documentContent !== lastSyncRef.current) {
      setLocalContent(documentContent);
      lastSyncRef.current = documentContent;
    }
  }, [documentContent]);

  // Calculate statistics
  const stats = useMemo(() => {
    const text = localContent;
    const chars = text.length;
    const words = text.trim() ? text.trim().split(/\s+/).length : 0;
    const lines = text.split('\n').length;
    
    // Calculate current line and column from cursor position
    const beforeCursor = text.slice(0, cursorPos);
    const lineNum = beforeCursor.split('\n').length;
    const lastNewline = beforeCursor.lastIndexOf('\n');
    const colNum = cursorPos - lastNewline;

    return { chars, words, lines, lineNum, colNum };
  }, [localContent, cursorPos]);

  // Handle text changes
  const handleChange = useCallback((e) => {
    if (isComposingRef.current) return;

    const newContent = e.target.value;
    const oldContent = localContent;
    const cursorPosition = e.target.selectionStart;

    // Find the difference
    let diffStart = 0;
    while (diffStart < oldContent.length && diffStart < newContent.length && oldContent[diffStart] === newContent[diffStart]) {
      diffStart++;
    }

    let oldEnd = oldContent.length;
    let newEnd = newContent.length;
    while (oldEnd > diffStart && newEnd > diffStart && oldContent[oldEnd - 1] === newContent[newEnd - 1]) {
      oldEnd--;
      newEnd--;
    }

    // Determine operation type
    const deletedLen = oldEnd - diffStart;
    const insertedText = newContent.slice(diffStart, newEnd);

    // Send operations to server
    if (deletedLen > 0) {
      sendEdit(EDIT.DELETE, diffStart, '', deletedLen);
    }
    if (insertedText.length > 0) {
      sendEdit(EDIT.INSERT, diffStart, insertedText);
    }

    setLocalContent(newContent);
    lastSyncRef.current = newContent;
  }, [localContent, sendEdit]);

  // Handle cursor movement and selection
  const handleSelect = useCallback((e) => {
    const pos = e.target.selectionStart;
    setCursorPos(pos);
    triggerPresence(pos);
  }, [triggerPresence]);

  // Handle key events for presence updates
  const handleKeyUp = useCallback((e) => {
    const pos = e.target.selectionStart;
    setCursorPos(pos);
    triggerPresence(pos);
  }, [triggerPresence]);

  // Handle mouse clicks for presence
  const handleClick = useCallback((e) => {
    const pos = e.target.selectionStart;
    setCursorPos(pos);
    triggerPresence(pos);
  }, [triggerPresence]);

  // IME composition handling
  const handleCompositionStart = useCallback(() => {
    isComposingRef.current = true;
  }, []);

  const handleCompositionEnd = useCallback((e) => {
    isComposingRef.current = false;
    handleChange(e);
  }, [handleChange]);

  // Render remote cursors (simplified - shows in stats bar)
  const remoteCursors = useMemo(() => {
    return users.filter(u => u.username !== currentUser?.username);
  }, [users, currentUser]);

  return (
    <motion.div
      initial={{ opacity: 0, y: 20 }}
      animate={{ opacity: 1, y: 0 }}
      transition={{ delay: 0.2 }}
      className="flex-1 flex flex-col glass rounded-2xl shadow-lg overflow-hidden"
    >
      {/* Toolbar */}
      <div className="flex items-center justify-between px-4 py-3 border-b border-white/20 bg-gradient-to-r from-violet-500/5 to-pink-500/5">
        <div className="flex items-center gap-4">
          {/* Document icon */}
          <div className="flex items-center gap-2">
            <div className="p-2 rounded-lg bg-gradient-to-br from-violet-500 to-pink-500">
              <Type className="w-4 h-4 text-white" />
            </div>
            <div>
              <h2 className="font-semibold text-gray-800 text-sm">Document</h2>
              <p className="text-xs text-gray-500">SPECTRA'26 Editor</p>
            </div>
          </div>

          {/* Connection status */}
          <div className={`flex items-center gap-1.5 px-3 py-1.5 rounded-full text-xs font-medium ${
            connected
              ? 'bg-emerald-100 text-emerald-700'
              : 'bg-amber-100 text-amber-700'
          }`}>
            {connected ? (
              <>
                <Wifi className="w-3.5 h-3.5" />
                Online
              </>
            ) : (
              <>
                <WifiOff className="w-3.5 h-3.5" />
                Offline
              </>
            )}
          </div>
        </div>

        {/* User info & logout */}
        <div className="flex items-center gap-3">
          {currentUser && (
            <div className="flex items-center gap-2 px-3 py-1.5 rounded-full bg-white/50">
              <div
                className="w-6 h-6 rounded-full flex items-center justify-center text-white text-xs font-medium"
                style={{ backgroundColor: currentUser.color?.hex }}
              >
                {currentUser.username.slice(0, 2).toUpperCase()}
              </div>
              <span className="text-sm font-medium text-gray-700">
                {currentUser.username}
              </span>
            </div>
          )}
          <motion.button
            whileHover={{ scale: 1.05 }}
            whileTap={{ scale: 0.95 }}
            onClick={logout}
            className="p-2 rounded-lg hover:bg-gray-100 text-gray-500 hover:text-gray-700 transition-colors"
            title="Logout"
          >
            <LogOut className="w-4 h-4" />
          </motion.button>
        </div>
      </div>

      {/* Editor area */}
      <div className="flex-1 relative">
        <textarea
          ref={textareaRef}
          value={localContent}
          onChange={handleChange}
          onSelect={handleSelect}
          onKeyUp={handleKeyUp}
          onClick={handleClick}
          onCompositionStart={handleCompositionStart}
          onCompositionEnd={handleCompositionEnd}
          placeholder="Start typing... Your changes sync in real-time with other collaborators."
          className="w-full h-full resize-none p-6 bg-transparent text-gray-800 placeholder-gray-400 focus:outline-none font-mono text-sm leading-relaxed"
          spellCheck={false}
        />

        {/* Remote cursor indicators (floating) */}
        {remoteCursors.length > 0 && (
          <div className="absolute top-2 right-2 flex flex-wrap gap-1">
            {remoteCursors.map(user => {
              const color = getUserColor(user.color);
              return (
                <motion.div
                  key={user.username}
                  initial={{ scale: 0 }}
                  animate={{ scale: 1 }}
                  className="flex items-center gap-1 px-2 py-1 rounded-full text-xs"
                  style={{ backgroundColor: `${color.hex}20`, color: color.hex }}
                >
                  <span className="w-1.5 h-1.5 rounded-full" style={{ backgroundColor: color.hex }} />
                  {user.username}
                </motion.div>
              );
            })}
          </div>
        )}
      </div>

      {/* Status bar */}
      <div className="flex items-center justify-between px-4 py-2 border-t border-white/20 bg-gradient-to-r from-gray-50/80 to-white/80 text-xs text-gray-500">
        {/* Statistics */}
        <div className="flex items-center gap-4">
          <div className="flex items-center gap-1.5">
            <AlignLeft className="w-3.5 h-3.5" />
            <span>Words: <strong className="text-gray-700">{stats.words}</strong></span>
          </div>
          <div className="flex items-center gap-1.5">
            <Hash className="w-3.5 h-3.5" />
            <span>Chars: <strong className="text-gray-700">{stats.chars}</strong></span>
          </div>
          <div>
            Lines: <strong className="text-gray-700">{stats.lines}</strong>
          </div>
        </div>

        {/* Cursor position */}
        <div className="flex items-center gap-4">
          <span>
            Ln <strong className="text-gray-700">{stats.lineNum}</strong>, Col <strong className="text-gray-700">{stats.colNum}</strong>
          </span>
          <span className="text-gray-300">|</span>
          <span>
            Users: <strong className="text-gray-700">{users.length}</strong>
          </span>
        </div>
      </div>
    </motion.div>
  );
}
