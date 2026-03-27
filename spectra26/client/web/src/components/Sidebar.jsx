import { motion, AnimatePresence } from 'framer-motion';
import { Users, Circle } from 'lucide-react';
import { useEditor } from '../context/EditorContext';

export default function Sidebar() {
  const { users, currentUser, getUserColor } = useEditor();

  return (
    <motion.div
      initial={{ x: 100, opacity: 0 }}
      animate={{ x: 0, opacity: 1 }}
      transition={{ type: 'spring', duration: 0.6 }}
      className="w-72 flex-shrink-0 glass rounded-2xl shadow-lg overflow-hidden"
    >
      {/* Header */}
      <div className="p-4 border-b border-white/20">
        <div className="flex items-center gap-3">
          <div className="p-2 rounded-xl bg-gradient-to-br from-violet-500 to-pink-500">
            <Users className="w-5 h-5 text-white" />
          </div>
          <div>
            <h2 className="font-semibold text-gray-800">Active Team</h2>
            <p className="text-xs text-gray-500">{users.length} collaborator{users.length !== 1 ? 's' : ''} online</p>
          </div>
        </div>
      </div>

      {/* User List */}
      <div className="p-3 space-y-2 max-h-[calc(100vh-300px)] overflow-y-auto">
        <AnimatePresence mode="popLayout">
          {users.map((user, index) => {
            const isCurrentUser = currentUser?.username === user.username;
            const color = getUserColor(user.color);

            return (
              <motion.div
                key={user.username}
                initial={{ opacity: 0, x: 20 }}
                animate={{ opacity: 1, x: 0 }}
                exit={{ opacity: 0, x: -20 }}
                transition={{ delay: index * 0.05 }}
                className={`relative p-3 rounded-xl transition-all ${
                  isCurrentUser
                    ? 'bg-gradient-to-r from-violet-100/80 to-pink-100/80 border border-violet-200'
                    : 'bg-white/50 hover:bg-white/80 border border-transparent'
                }`}
              >
                <div className="flex items-center gap-3">
                  {/* Avatar with pulse indicator */}
                  <div className="relative">
                    <div
                      className={`w-10 h-10 rounded-full flex items-center justify-center text-white font-medium text-sm shadow-lg`}
                      style={{ backgroundColor: color.hex }}
                    >
                      {user.username.slice(0, 2).toUpperCase()}
                    </div>
                    {/* Online pulse indicator */}
                    <motion.div
                      animate={{ scale: [1, 1.2, 1] }}
                      transition={{ duration: 2, repeat: Infinity }}
                      className="absolute -bottom-0.5 -right-0.5 w-3.5 h-3.5 rounded-full bg-emerald-400 border-2 border-white"
                    />
                  </div>

                  {/* User info */}
                  <div className="flex-1 min-w-0">
                    <div className="flex items-center gap-2">
                      <span className="font-medium text-gray-800 truncate">
                        {user.username}
                      </span>
                      {isCurrentUser && (
                        <span className="text-xs px-2 py-0.5 rounded-full bg-violet-500 text-white">
                          You
                        </span>
                      )}
                    </div>
                    <div className="flex items-center gap-1.5 text-xs text-gray-500 mt-0.5">
                      <Circle className="w-2 h-2 fill-current" style={{ color: color.hex }} />
                      <span>Cursor at position {user.cursor}</span>
                    </div>
                  </div>
                </div>

                {/* Activity indicator bar */}
                <motion.div
                  initial={{ scaleX: 0 }}
                  animate={{ scaleX: 1 }}
                  className="absolute bottom-0 left-0 right-0 h-0.5 rounded-full origin-left"
                  style={{ backgroundColor: color.hex }}
                />
              </motion.div>
            );
          })}
        </AnimatePresence>

        {/* Empty state */}
        {users.length === 0 && (
          <motion.div
            initial={{ opacity: 0 }}
            animate={{ opacity: 1 }}
            className="text-center py-8 text-gray-400"
          >
            <Users className="w-12 h-12 mx-auto mb-3 opacity-30" />
            <p className="text-sm">Waiting for collaborators...</p>
          </motion.div>
        )}
      </div>

      {/* Connection status footer */}
      <div className="p-4 border-t border-white/20">
        <div className="flex items-center gap-2 text-xs">
          <motion.div
            animate={{ opacity: [0.5, 1, 0.5] }}
            transition={{ duration: 2, repeat: Infinity }}
            className="w-2 h-2 rounded-full bg-emerald-400"
          />
          <span className="text-gray-500">Live sync active</span>
        </div>
      </div>
    </motion.div>
  );
}
