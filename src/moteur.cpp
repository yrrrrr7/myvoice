// Pont entre la page web et le traitement du son (dsp.h).
#include "dsp.h"
static Moteur m; static Reglages r; static float in[BLOC], out[BLOC];
#define X(n) extern "C" __attribute__((export_name(#n)))
X(entree) float* entree() { return in; }
X(sortie) float* sortie() { return out; }
X(regler) void regler(double config,double hauteur,double basses,double volume,double bruit,int robot,int actif,double clean) { r.config=config; r.hauteur=hauteur; r.basses=basses; r.volume=volume; r.bruit=bruit; r.robot=robot; r.actif=actif; r.clean=clean; }
X(traiter) float traiter() { m.traiter(in,out,r); return m.niveau; }
X(appris) int appris() { return m.clean.appris*100/Clean::UTILE; }
