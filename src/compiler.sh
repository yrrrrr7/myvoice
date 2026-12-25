python3 -m ziglang c++ -target wasm32-wasi -mexec-model=reactor -O3 -ffast-math -msimd128 -fno-exceptions -fno-rtti -s src/moteur.cpp -o moteur.wasm
