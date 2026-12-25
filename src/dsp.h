// Traitement du son de MaVoix (48 kHz, blocs de 10 ms).
#pragma once
#include <cmath>
#include <cstring>
#include <algorithm>
#include "filtres.h"
const int FREQ = 48000, BLOC = 480;
const double PI = 3.14159265358979323846;
struct Reglages { double config=100, hauteur=0, basses=0, volume=0, bruit=-50; bool robot=false, actif=true; };

inline double rmsDe(const double* x) { double s=0; for (int i=0;i<BLOC;i++) s+=x[i]*x[i]; return std::sqrt(s/BLOC); }
inline double rampe(double a, double b, int i) { return a+(b-a)*i/(BLOC-1); }

// Hauteur : relit la voix plus lentement ou plus vite, et saute à l'endroit
// le plus ressemblant, avec un fondu, pour rester dans le direct.
struct Hauteur {
    static const int T=9600, R=720;
    double buf[T]={0}; double pos=0; bool lance=false;
    void lire(double d, double r, double* o) { for (int i=0;i<BLOC;i++) { double x=d+r*i; int k=(int)x; double f=x-k; o[i]=buf[k]*(1-f)+buf[k+1]*f; } }
    int saut(int base, int portee, int tard, double r) {
        int fin = r<1 ? tard : tard-R, deb = fin-R, best=0; double top=-1e300, e=0;
        for (int j=0;j<portee;j++) e+=buf[deb+j]*buf[deb+j];
        for (int k=0;k<=R;k++) {
            double c=0; for (int j=0;j<portee;j++) c+=buf[deb+k+j]*buf[base+j];
            c/=std::sqrt(std::max(e,0.0)+1e-6);
            if (c>top) { top=c; best=k; }
            if (k<R) e+=buf[deb+k+portee]*buf[deb+k+portee]-buf[deb+k]*buf[deb+k];
        }
        return deb+best;
    }
    void traiter(double* x, double demi) {
        std::memmove(buf,buf+BLOC,(T-BLOC)*sizeof(double)); std::memcpy(buf+T-BLOC,x,BLOC*sizeof(double));
        if (std::fabs(demi)<0.01) { lance=false; return; }
        double r=std::pow(2,demi/12); int portee=(int)std::ceil(BLOC*r)+2, tard=T-portee;
        if (!lance) { pos=tard-R; lance=true; } else pos-=BLOC;
        if (tard-2*R<=pos && pos+(r-1)*BLOC<=tard) lire(pos,r,x);
        else {
            int base=(int)std::min(std::max(pos,0.0),(double)tard), n=saut(base,portee,tard,r);
            double a[BLOC], b[BLOC]; lire(base,r,a); lire(n,r,b);
            for (int i=0;i<BLOC;i++) { double f=0.5-0.5*std::cos(PI*(i+0.5)/BLOC); x[i]=a[i]*(1-f)+b[i]*f; }
            pos=n;
        }
        pos+=r*BLOC;
    }
};

// Le son « config micro grave » : deux bandes filtrées puis compressées à part.
struct Config {
    static const int N=2048;
    float z[N-1+BLOC]={0}; double force=-1, env=1e-3, gain=1, envs[2]={1e-3,1e-3}, gains[2]={1,1};
    void traiter(double* x, double f) {
        std::memmove(z,z+BLOC,(N-1)*sizeof(float)); for (int i=0;i<BLOC;i++) z[N-1+i]=(float)x[i];
        if (force<0) force=f;
        if (f==0 && force==0) return;
        double r=rmsDe(x); env+=(r-env)*(r>env?0.6:0.06);
        double g=std::min(std::pow(0.12/std::max(env,1e-5),0.8),8.0), g0=gain; gain=g;
        double tot[BLOC]={0}; const float* fir[2]={FIR_BAS,FIR_HAUT}; const double cible[2]={0.42,0.09}, maxi[2]={4,1};
        for (int k=0;k<2;k++) {
            double y[BLOC];
            for (int n=0;n<BLOC;n++) { float s=0; const float *p=z+n,*h=fir[k]; for (int i=0;i<N;i++) s+=p[i]*h[i]; y[n]=s*rampe(g0,g,n); }
            r=rmsDe(y); envs[k]+=(r-envs[k])*(r>envs[k]?0.8:0.08);
            double b=std::min(cible[k]/std::max(envs[k],1e-5),maxi[k]);
            for (int n=0;n<BLOC;n++) tot[n]+=y[n]*rampe(gains[k],b,n);
            gains[k]=b;
        }
        for (int n=0;n<BLOC;n++) { double d=rampe(force,f,n); x[n]=x[n]*(1-d)+tot[n]*d; }
        force=f;
    }
};

struct Basses {
    double s1=0, s2=0;
    void traiter(double* x, double db) {
        double a=std::pow(10,db/40), w=2*PI*200/FREQ, c=std::cos(w), s=std::sin(w)/std::sqrt(2.0), r=2*std::sqrt(a)*s;
        double d0=(a+1)+(a-1)*c+r, b0=a*((a+1)-(a-1)*c+r)/d0, b1=2*a*((a-1)-(a+1)*c)/d0, b2=a*((a+1)-(a-1)*c-r)/d0;
        double a1=-2*((a-1)+(a+1)*c)/d0, a2=((a+1)+(a-1)*c-r)/d0;
        for (int i=0;i<BLOC;i++) { double y=b0*x[i]+s1; s1=b1*x[i]-a1*y+s2; s2=b2*x[i]-a2*y; x[i]=y; }
    }
};

struct Moteur {
    Hauteur hauteur; Config config; Basses basses;
    double porte=1, gain=1, env=0.03, ampli=1; int maintien=0, phase=0; volatile int muet=0;   // muet : blocs de silence total reçus du micro
    volatile float niveau=0;
    void traiter(const float* in, float* out, const Reglages& r) {
        double x[BLOC]; for (int i=0;i<BLOC;i++) x[i]=in[i];
        double brut=rmsDe(x); muet = brut<1e-6 ? std::min(muet+1,1000) : 0;
        if (r.actif) {
            bool parle = r.bruit<=-60 || 20*std::log10(brut+1e-9)>r.bruit;
            maintien = parle ? 20 : std::max(0,maintien-1);
            double c = maintien?1:0, n = porte+(c-porte)*(maintien?0.7:0.15);
            for (int i=0;i<BLOC;i++) x[i]*=rampe(porte,n,i);
            porte=n;
            // Même niveau pour toutes les voix : ne bouge que quand on parle, 19 dB de plus au maximum.
            if (brut>0.003&&maintien==20) env+=(brut-env)*(brut>env?0.25:0.01);
            double a=std::min(std::max(0.2/std::max(env,1e-4),0.5),9.0);
            for (int i=0;i<BLOC;i++) x[i]*=rampe(ampli,a,i);
            ampli=a;
            hauteur.traiter(x,r.hauteur);
            if (r.robot) for (int i=0;i<BLOC;i++) x[i]*=std::sin(2*PI*50*(phase+i)/FREQ)*1.4;
            phase=(phase+BLOC)%FREQ;
            config.traiter(x,r.config/100);
            basses.traiter(x,r.basses);
            double g=std::pow(10,r.volume/20);
            for (int i=0;i<BLOC;i++) x[i]*=rampe(gain,g,i);
            gain=g;
        }
        for (int i=0;i<BLOC;i++) { double m=std::fabs(x[i]); if (m>0.7) x[i]=std::copysign(0.7+0.3*std::tanh((m-0.7)/0.3),x[i]); out[i]=(float)x[i]; }
        niveau=(float)std::max(rmsDe(x),niveau*0.85);
    }
};
