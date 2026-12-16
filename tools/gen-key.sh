#!/bin/sh
# Make a fresh random per-ring SipHash key (16 bytes, 32 hex chars) at keys/ring.key (gitignored).
# Refuses to overwrite. Your phone app needs the same value. Never commit or share it.
set -e
cd "$(dirname "$0")/.."
mkdir -p keys
[ -e keys/ring.key ] && { echo "keys/ring.key exists; not overwriting"; exit 1; }
umask 077
od -An -N16 -tx1 /dev/urandom | tr -d ' \n' > keys/ring.key
echo >> keys/ring.key
echo "wrote keys/ring.key (32 hex chars). Back it up: the app that reads the ring needs the same value."
