#!/bin/sh
# Fabrique MyVoice.exe et version.json (demande mingw-w64). Augmenter VERSION dans version.h pour que tout le monde reçoive la mise à jour.
set -e
cd "$(dirname "$0")"
python3 -c "import json;print(json.dumps(open('../../voix.json',encoding='utf-8').read(),ensure_ascii=False))" > voix_depart.h
x86_64-w64-mingw32-windres app.rc -O coff -o app.res
x86_64-w64-mingw32-g++ -O3 -ffast-math -s -static -mwindows -finput-charset=UTF-8 $OPTIONS main.cpp app.res -o "${SORTIE:-../../MyVoice.exe}" -lgdiplus -ldwmapi -lole32 -luuid -lshell32 -lgdi32 -luser32 -ladvapi32 -lwinhttp -lbcrypt
[ -n "$SORTIE" ] || python3 -c "
import hashlib,json,re
v=int(re.search(r'VERSION (\d+)',open('version.h').read())[1])
json.dump({'version':v,'sha256':hashlib.sha256(open('../../MyVoice.exe','rb').read()).hexdigest()},open('../../version.json','w'))"
