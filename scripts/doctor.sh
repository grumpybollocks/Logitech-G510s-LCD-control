#!/bin/bash
# "G510 LCD - Doctor" launcher (2026-11-30): checks the whole G510 setup, fixes
# what it can at user level (never root), and says what is left for you.
DIR="$(cd "$(dirname "$0")/.." && pwd)"
echo "=== G510 doctor ==="
echo ""
python3 -I "$DIR/src/g510_doctor.py" --fix
echo ""
echo "Last after-update check: ${XDG_STATE_HOME:-$HOME/.local/state}/g510-doctor/last-report.txt"
read -r -p "Press Enter to close..." _ || true
