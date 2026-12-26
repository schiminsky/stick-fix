#!/bin/sh
# Monta dist/ (pronto para copiar para a raiz do SD) e stick-fix.zip.
set -e
cd "$(dirname "$0")"
TID=4200000000005710
NSP=sysmodule/out/nintendo_nx_arm64_armv8a/release/sysmodule.nsp
[ -f "$NSP" ] || { echo "faca o build antes (falta $NSP)"; exit 1; }

rm -rf dist
mkdir -p dist/atmosphere/contents/$TID/flags
cp "$NSP" dist/atmosphere/contents/$TID/exefs.nsp
cp sysmodule/toolbox.json dist/atmosphere/contents/$TID/toolbox.json
: > dist/atmosphere/contents/$TID/flags/boot2.flag

rm -f stick-fix.zip
(cd dist && zip -qr ../stick-fix.zip atmosphere)
echo "dist/ e stick-fix.zip prontos"
