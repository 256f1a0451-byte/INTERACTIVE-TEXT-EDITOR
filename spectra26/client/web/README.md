# SPECTRA'26 Web Frontend

A professional, high-end React.js frontend for the SPECTRA'26 Collaborative Rich Text Editor.

## Features

- **Real-time Collaboration** - Live document editing with multiple users
- **Active Team Sidebar** - Dynamic user presence with pulse indicators
- **System Chat** - Real-time messaging between collaborators
- **Vivid Aesthetic Theme** - Apple-style glassmorphism with pastel gradients
- **WebSocket Protocol** - Binary framed messages matching the C server protocol

## Tech Stack

- **React.js** (Vite)
- **Tailwind CSS**
- **Lucide React** (icons)
- **Framer Motion** (animations)

## Protocol Messages

| Action | MSG ID (hex) | Direction |
|--------|--------------|-----------|
| Auth Request | `0x01` | → Server |
| Auth Acknowledge | `0x02` | ← Server |
| Auth Deny | `0x03` | ← Server |
| Edit Operation | `0x10` | ↔ Bidirectional |
| Sync State | `0x20` | ← Server |
| Presence Broadcast | `0x30` | ← Server |
| Cursor Update | `0x31` | → Server |
| Chat | `0x50` | → Server |
| Chat Broadcast | `0x51` | ← Server |

## Getting Started

### 1. Install Dependencies
```bash
npm install
```

### 2. Start the WebSocket Proxy
The proxy bridges the React frontend (WebSocket) to the C backend (TCP):
```bash
pip install websockets
python ws_proxy.py
```

### 3. Start the Development Server
```bash
npm run dev
```

### 4. Start the C Backend Server
```bash
cd ../../server
./spectra_server --port 8080 --doc demo
```

### 5. Open the App
Navigate to http://localhost:5173 in your browser.

## Build for Production
```bash
npm run build
```

The built files will be in the `dist/` directory.

## Architecture

```
React Frontend (5173) <--WS--> ws_proxy.py (8081) <--TCP--> C Server (8080)
```
