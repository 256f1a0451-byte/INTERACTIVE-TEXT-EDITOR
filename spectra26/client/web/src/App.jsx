import { EditorProvider, useEditor } from './context/EditorContext';
import LoginModal from './components/LoginModal';
import Editor from './components/Editor';
import Sidebar from './components/Sidebar';
import ChatPanel from './components/ChatPanel';
import { motion } from 'framer-motion';
import { Sparkles } from 'lucide-react';

function AppContent() {
  const { isAuthenticated } = useEditor();

  if (!isAuthenticated) {
    return <LoginModal />;
  }

  return (
    <div className="min-h-screen p-6">
      {/* Header */}
      <motion.header
        initial={{ opacity: 0, y: -20 }}
        animate={{ opacity: 1, y: 0 }}
        className="flex items-center justify-between mb-6"
      >
        <div className="flex items-center gap-3">
          <div className="p-2 rounded-xl bg-gradient-to-br from-violet-500 to-pink-500 shadow-lg shadow-violet-500/25">
            <Sparkles className="w-6 h-6 text-white" />
          </div>
          <div>
            <h1 className="text-xl font-bold bg-gradient-to-r from-violet-600 to-pink-600 bg-clip-text text-transparent">
              SPECTRA&apos;26
            </h1>
            <p className="text-xs text-gray-500">Collaborative Rich Text Editor</p>
          </div>
        </div>
      </motion.header>

      {/* Main Layout */}
      <div className="flex gap-6 h-[calc(100vh-120px)]">
        {/* Editor */}
        <Editor />
        
        {/* Sidebar */}
        <Sidebar />
      </div>

      {/* Chat Panel */}
      <ChatPanel />
    </div>
  );
}

function App() {
  return (
    <EditorProvider>
      <AppContent />
    </EditorProvider>
  );
}

export default App
