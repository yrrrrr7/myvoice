// Tourne dans le fil audio du navigateur : découpe en blocs de 10 ms et appelle le moteur.
class MaVoix extends AudioWorkletProcessor {
  constructor(o) {
    super();
    const m = new WebAssembly.Module(o.processorOptions.wasm);
    this.e = new WebAssembly.Instance(m, {}).exports;
    this.e._initialize?.();
    this.in = new Float32Array(this.e.memory.buffer, this.e.entree(), 480);
    this.out = new Float32Array(this.e.memory.buffer, this.e.sortie(), 480);
    this.n = 0; this.file = new Float32Array(4096); this.r = 0; this.w = 480 + 128;   // réserve de départ
    this.k = 0; this.max = 0;
    const regle = r => this.e.regler(r.config, r.hauteur, r.basses, r.volume, r.bruit, r.robot ? 1 : 0, r.actif ? 1 : 0, r.clean || 0);
    regle(o.processorOptions.reglages);
    this.port.onmessage = m => regle(m.data);
  }
  process(ins, outs) {
    const x = ins[0][0], y = outs[0][0];
    for (let i = 0; i < y.length; i++) {
      this.in[this.n++] = x ? x[i] : 0;
      if (this.n === 480) {
        this.n = 0; this.max = Math.max(this.max, this.e.traiter());
        for (let j = 0; j < 480; j++) this.file[this.w++ & 4095] = this.out[j];
      }
      y[i] = this.file[this.r++ & 4095];
    }
    for (let c = 1; c < outs[0].length; c++) outs[0][c].set(y);
    if (++this.k >= 12) { this.port.postMessage(this.max); this.k = 0; this.max = 0; }
    return true;
  }
}
registerProcessor('mavoix', MaVoix);
