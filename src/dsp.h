// Traitement du son de MaVoix (48 kHz, blocs de 10 ms).
#pragma once
#include <cmath>
#include <cstring>
#include <algorithm>
#include "filtres.h"
const int FREQ = 48000, BLOC = 480;
const double PI = 3.14159265358979323846;
struct Reglages { double config=100, hauteur=0, basses=0, volume=0, bruit=-50, clean=0; bool robot=false, actif=true; };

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

// Voix « Clean » : pendant les premières secondes de parole, mesure la voix et le micro,
// puis corrige doucement les fréquences pour approcher une voix chaude et nette.
#include "cible_clean.h"
struct Clean {
    static const int M=12, T=4096, N=1024, UTILE=1200;     // UTILE : 12 s de parole
    double gains[M]={0}; int appris=0; volatile int version=0;
    double somme[M]={0}, re[T], im[T]; float z[N-1+BLOC]={0}, hist[2048]={0}, h[N], h0[N]; double dose=0; int vus=0, compte=0; bool pret=false, fondu=false;
    static double centre(int k) { static const double c[M]={80,125,200,315,500,800,1250,2000,3150,5000,8000,12000}; return c[k]; }
    static double bord(int k) { return k==0?56:k==M?15000:std::sqrt(centre(k-1)*centre(k)); }
    void fft(int n, int sens) {
        for (int i=1,j=0;i<n;i++) { int b=n>>1; for (;j&b;b>>=1) j^=b; j^=b; if (i<j) { std::swap(re[i],re[j]); std::swap(im[i],im[j]); } }
        for (int l=2;l<=n;l<<=1) { double a=sens*2*PI/l, wr=std::cos(a), wi=std::sin(a); for (int i=0;i<n;i+=l) { double cr=1,ci=0; for (int k=0;k<l/2;k++) { int u=i+k,v=u+l/2; double xr=re[v]*cr-im[v]*ci, xi=re[v]*ci+im[v]*cr; re[v]=re[u]-xr; im[v]=im[u]-xi; re[u]+=xr; im[u]+=xi; double t=cr*wr-ci*wi; ci=cr*wi+ci*wr; cr=t; } } }
    }
    void filtre() {        // courbe en dB -> filtre sans retard
        std::memcpy(h0,h,sizeof h); fondu=pret;
        for (int i=0;i<=T/2;i++) {
            double f=std::max(20.0,(double)i*FREQ/T), db; int k=0; while (k<M-1&&f>centre(k+1)) k++;
            if (f<=centre(0)) db=f<60?gains[0]-12*std::log2(60/f):gains[0]; else if (k>=M-1) db=gains[M-1]; else { double u=std::log(f/centre(k))/std::log(centre(k+1)/centre(k)); u=u*u*(3-2*u); db=gains[k]*(1-u)+gains[k+1]*u; }
            re[i]=db*std::log(10.0)/20; im[i]=0; if (i&&i<T/2) { re[T-i]=re[i]; im[T-i]=0; }
        }
        fft(T,1); for (int i=0;i<T;i++) { re[i]/=T; im[i]=0; if (i&&i<T/2) re[i]*=2; else if (i>T/2) re[i]=0; }
        fft(T,-1); for (int i=0;i<T;i++) { double e=std::exp(re[i]), a=im[i]; re[i]=e*std::cos(a); im[i]=e*std::sin(a); }
        fft(T,1); for (int i=0;i<N;i++) h[N-1-i]=(float)(re[i]/T*(i>N-128?(N-i)/128.0:1)); pret=true;
    }
    void apprendre(const double* x) {
        std::memmove(hist,hist+BLOC,(2048-BLOC)*sizeof(float)); for (int i=0;i<BLOC;i++) hist[2048-BLOC+i]=(float)x[i];
        if (++compte%2) { appris++; return; }
        for (int i=0;i<2048;i++) { re[i]=hist[i]*(0.5-0.5*std::cos(2*PI*i/2047)); im[i]=0; } fft(2048,-1);
        for (int k=0;k<M;k++) { double e=0; int a=(int)std::ceil(bord(k)*2048/FREQ), b=std::max(a+1,(int)std::ceil(bord(k+1)*2048/FREQ)); for (int i=a;i<b;i++) e+=re[i]*re[i]+im[i]*im[i]; somme[k]+=e/(b-a); }
        appris++; if (appris%100>1&&appris<UTILE) return;
        double d[M], m=0, p=std::min(1.0,appris/500.0); for (int k=0;k<M;k++) d[k]=10*std::log10(somme[k]+1e-12); for (int k=2;k<9;k++) m+=d[k]/7;
        for (int k=0;k<M;k++) { double g=CIBLE_CLEAN[k]-(d[k]-m); double haut=k==0||k==M-1?7:12; gains[k]=0.9*p*std::min(haut,std::max(-12.0,g)); }     // 90 % du chemin : reste naturel
        version++;
    }
    void traiter(double* x, double cible, bool parle) {
        if (cible<=0&&dose<=0) return;
        if (cible>0&&parle&&appris<UTILE) apprendre(x);
        if (!pret||vus!=version) { vus=version; filtre(); }
        std::memmove(z,z+BLOC,(N-1)*sizeof(float)); for (int i=0;i<BLOC;i++) z[N-1+i]=(float)x[i];
        for (int n=0;n<BLOC;n++) {
            float a=0,b=0; const float* p=z+n; for (int i=0;i<N;i++) a+=p[i]*h[i]; if (fondu) { for (int i=0;i<N;i++) b+=p[i]*h0[i]; double u=rampe(0,1,n); a=(float)(a*u+b*(1-u)); }
            double q=rampe(dose,cible,n); x[n]=x[n]*(1-q)+a*q;
        }
        fondu=false; dose=cible;
    }
    void poser(const double* g) { for (int k=0;k<M;k++) gains[k]=g[k]; appris=UTILE; version++; }
    void oublier() { for (int k=0;k<M;k++) gains[k]=somme[k]=0; appris=0; version++; }
};

struct Moteur {
    Hauteur hauteur; Config config; Basses basses; Clean clean;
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
            clean.traiter(x,r.clean/100,maintien==20&&brut>0.003);      // avant la hauteur : le calibrage est le même pour toutes les voix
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
