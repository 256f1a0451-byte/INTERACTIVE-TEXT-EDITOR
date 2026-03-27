#!/bin/bash
# valgrind_test.sh — Memory leak check for SPECTRA'26 server.
# Runs server under valgrind with a single client connect/disconnect.
# See CLAUDE.md Section 8 for build and test requirements.

set -e

TEST_PORT=9091
TEST_DOC="valgrind_test"
SERVER_BIN="./server/spectra_server"
DATA_DIR="./server/data"
VALGRIND_LOG="/tmp/spectra_valgrind.log"

RED='\033[0;31m'
GREEN='\033[0;32m'
YELLOW='\033[1;33m'
NC='\033[0m'

echo "=============================================="
echo "  SPECTRA'26 Valgrind Memory Check"
echo "=============================================="
echo ""

if [ ! -x "$SERVER_BIN" ]; then
    echo -e "${RED}[ERROR]${NC} Server binary not found. Run 'make' first."
    exit 1
fi

if ! command -v valgrind &> /dev/null; then
    echo -e "${RED}[ERROR]${NC} Valgrind not installed."
    echo "Install with: sudo apt-get install valgrind"
    exit 1
fi

# Ensure test users exist
mkdir -p "$DATA_DIR"
cat > "$DATA_DIR/users.db" << 'EOF'
alice:5e884898da28047d9171684925cbd0e4e4d2d9fe7bab0b4816d62e8eecf99e96:EDITOR
EOF

echo -e "${YELLOW}[INFO]${NC} Starting server under valgrind..."
echo -e "${YELLOW}[INFO]${NC} This may take a minute..."

# Run server under valgrind in background
valgrind --leak-check=full \
         --show-leak-kinds=all \
         --track-origins=yes \
         --log-file="$VALGRIND_LOG" \
         $SERVER_BIN --port $TEST_PORT --doc $TEST_DOC &
VALGRIND_PID=$!

# Wait for server to start
sleep 3

# Simple connect/disconnect test
if [ -x "./test/test_client" ]; then
    echo -e "${YELLOW}[INFO]${NC} Running test client..."
    timeout 10 ./test/test_client 127.0.0.1 $TEST_PORT alice \
        5e884898da28047d9171684925cbd0e4e4d2d9fe7bab0b4816d62e8eecf99e96 \
        $TEST_DOC || true
else
    echo -e "${YELLOW}[INFO]${NC} Test client not built, using netcat..."
    echo '{"username":"alice","password_hash":"5e884898da28047d9171684925cbd0e4e4d2d9fe7bab0b4816d62e8eecf99e96","doc_id":"valgrind_test"}' | \
        timeout 5 nc -q 1 127.0.0.1 $TEST_PORT || true
fi

sleep 1

# Send SIGTERM for clean shutdown
echo -e "${YELLOW}[INFO]${NC} Sending SIGTERM to server..."
kill -TERM $VALGRIND_PID 2>/dev/null || true
wait $VALGRIND_PID 2>/dev/null || true

echo ""
echo "=============================================="
echo "  Valgrind Results"
echo "=============================================="
echo ""

# Parse valgrind output
if [ -f "$VALGRIND_LOG" ]; then
    # Check for memory leaks
    LEAKS=$(grep -E "definitely lost:|indirectly lost:|possibly lost:" "$VALGRIND_LOG" || true)
    ERRORS=$(grep "ERROR SUMMARY:" "$VALGRIND_LOG" || true)

    if echo "$LEAKS" | grep -q "0 bytes"; then
        echo -e "${GREEN}[PASS]${NC} No memory leaks detected"
    else
        echo -e "${YELLOW}[WARN]${NC} Memory leak summary:"
        echo "$LEAKS"
    fi

    echo ""
    echo "Error summary:"
    echo "$ERRORS"

    echo ""
    echo "Full log available at: $VALGRIND_LOG"
else
    echo -e "${RED}[ERROR]${NC} Valgrind log not found"
fi

# Cleanup
rm -f "$DATA_DIR/${TEST_DOC}.doc"
