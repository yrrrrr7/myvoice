// My Voice pour Windows : modificateur de micro, avec mises à jour depuis GitHub.
#define UNICODE
#define _UNICODE
#define _WIN32_WINNT 0x0A00
#define NOMINMAX
#include <windows.h>
#include <windowsx.h>
#include <dwmapi.h>
#include <algorithm>
namespace Gdiplus { using std::min; using std::max; }
#include <objidl.h>
#include <gdiplus.h>
#include <shlobj.h>
#include <string>
#include <vector>
#include <map>
#include <array>
#include <cwctype>
#include <winhttp.h>
#include <bcrypt.h>
#include <shobjidl.h>
#include <shellapi.h>
#include "../dsp.h"
#include "version.h"
#ifndef ATTENTE
#define ATTENTE 60000
#endif
#ifndef HOTE
#define HOTE L"yrrrrr7.github.io"
#define PORT 443
#define CHEMIN L"/myvoice/"
#endif
#define MA_NO_DECODING
#define MA_NO_ENCODING
#define MA_NO_ENGINE
#define MA_NO_NODE_GRAPH
#define MA_NO_RESOURCE_MANAGER
#define MINIAUDIO_IMPLEMENTATION
#include "miniaudio.h"
using std::wstring;

// ---------- audio
struct Verrou { CRITICAL_SECTION c; Verrou(){InitializeCriticalSection(&c);} void prendre(){EnterCriticalSection(&c);} void rendre(){LeaveCriticalSection(&c);} };
Verrou gVerrou; Reglages gReglages;

struct File {   // réserve entre deux appareils qui n'ont pas la même horloge
    static const int MAXI=3840, RES=960; float d[MAXI+BLOC]; int n=0; bool pret=false; Verrou v;
    void vider() { v.prendre(); n=0; pret=false; v.rendre(); }
    void ajouter(const float* x) {
        v.prendre(); memcpy(d+n,x,BLOC*sizeof(float)); n+=BLOC;
        if (n>MAXI) { memmove(d,d+n-RES,RES*sizeof(float)); n=RES; }
        v.rendre();
    }
    void lire(float* o, int k) {
        v.prendre();
        if (!pret && n>=std::max(RES,k)) pret=true;
        if (!pret || n<k) { pret=false; memset(o,0,k*sizeof(float)); }
        else { memcpy(o,d,k*sizeof(float)); n-=k; memmove(d,d+k,n*sizeof(float)); }
        v.rendre();
    }
};
struct Appareil { wstring nom; ma_device_id id; bool defaut; };
std::vector<Appareil> gMicros, gSorties;
ma_context gCtx; bool gCtxOk=false;
ma_device gDev[3]; int gNbDev=0;
File gFiles[2]; int gNbFiles=0;
Moteur* gMoteur=nullptr; float gBloc[BLOC]; int gRempli=0;

wstring large(const char* s) { int n=MultiByteToWideChar(CP_UTF8,0,s,-1,0,0); wstring w(n,0); MultiByteToWideChar(CP_UTF8,0,s,-1,&w[0],n); w.resize(n?n-1:0); return w; }
wstring minus(wstring s) { for (auto& c:s) c=towlower(c); return s; }
bool contient(const wstring& s, const wchar_t* t) { return minus(s).find(t)!=wstring::npos; }
bool estCable(const wstring& s) { return contient(s,L"vb-audio")||contient(s,L"voicemeeter")||contient(s,L"cable input")||contient(s,L"cable output"); }

void rappelMicro(ma_device*, void*, const void* in, ma_uint32 n) {
    const float* x=(const float*)in; if (!x) return;
    for (ma_uint32 i=0;i<n;i++) {
        gBloc[gRempli++]=x[i];
        if (gRempli==BLOC) {
            gRempli=0; gVerrou.prendre(); Reglages r=gReglages; gVerrou.rendre();
            float y[BLOC]; gMoteur->traiter(gBloc,y,r);
            for (int k=0;k<gNbFiles;k++) gFiles[k].ajouter(y);
        }
    }
}
void rappelSortie(ma_device* d, void* out, const void*, ma_uint32 n) {
    float* o=(float*)out; File* f=(File*)d->pUserData;
    while (n) { int k=std::min<ma_uint32>(n,BLOC); f->lire(o,k); o+=k; n-=k; }
}
Clean* gEnCours=nullptr; wstring gMicroActif, gMicroEnCours;      // calibrage commencé : il reprend où il en était
void arreterAudio() {
    while (gNbDev>0) ma_device_uninit(&gDev[--gNbDev]);
    if (gMoteur&&gMoteur->clean.appris>0&&gMoteur->clean.appris<Clean::UTILE) { if (!gEnCours) gEnCours=new Clean; *gEnCours=gMoteur->clean; gMicroEnCours=gMicroActif; }
    delete gMoteur; gMoteur=nullptr;
}
bool ouvrir(bool micro, ma_device_id* id, File* f, ma_result& err) {
    ma_device_config c=ma_device_config_init(micro?ma_device_type_capture:ma_device_type_playback);
    (micro?c.capture.pDeviceID:c.playback.pDeviceID)=id;
    (micro?c.capture.format:c.playback.format)=ma_format_f32;
    (micro?c.capture.channels:c.playback.channels)=1;
    c.sampleRate=FREQ; c.periodSizeInFrames=BLOC; c.performanceProfile=ma_performance_profile_low_latency;
    c.dataCallback=micro?rappelMicro:rappelSortie; c.pUserData=f;
    err=ma_device_init(&gCtx,&c,&gDev[gNbDev]);
    if (err==MA_SUCCESS) gNbDev++;
    return err==MA_SUCCESS;
}
double gAppris[Clean::M]; bool gAppriseOk=false;
bool demarrerAudio(Appareil& micro, std::vector<Appareil*> sorties, ma_result& err) {
    arreterAudio(); gMoteur=new Moteur; if (gAppriseOk) gMoteur->clean.poser(gAppris); else if (gEnCours&&gMicroEnCours==micro.nom) gMoteur->clean=*gEnCours; gMicroActif=micro.nom; gRempli=0; gNbFiles=(int)sorties.size();
    bool ok=true;
    for (int k=0;k<gNbFiles && ok;k++) { gFiles[k].vider(); ok=ouvrir(false,&sorties[k]->id,&gFiles[k],err); }
    ok = ok && ouvrir(true,&micro.id,nullptr,err);
    for (int k=0;k<gNbDev && ok;k++) { err=ma_device_start(&gDev[k]); ok=err==MA_SUCCESS; }
    if (!ok) arreterAudio();
    return ok;
}
void lister() {
    gMicros.clear(); gSorties.clear();
    if (!gCtxOk) return;
    ma_device_info *p,*c; ma_uint32 np,nc;
    if (ma_context_get_devices(&gCtx,&p,&np,&c,&nc)!=MA_SUCCESS) return;
    for (ma_uint32 i=0;i<nc;i++) gMicros.push_back({large(c[i].name),c[i].id,c[i].isDefault!=0});
    for (ma_uint32 i=0;i<np;i++) gSorties.push_back({large(p[i].name),p[i].id,p[i].isDefault!=0});
}

// ---------- fenêtre, entièrement dessinée
using namespace Gdiplus;
const int LARG=460; int HAUT=738, gBas=0;      // gBas : hauteur ajoutée par les rangées de voix en plus
typedef RectF Rf;
struct Theme { const wchar_t* nom; Color haut,bas,carte,survol,bord,texte,doux,accent,surAccent,lueur,accent2,amb1,amb2; };
Color hx(unsigned v, int a=255) { return Color(a,v>>16&255,v>>8&255,v&255); }
const Theme THEMES[3]={      // accent2 : bas des dégradés ; amb1, amb2 : lumières d'ambiance du fond
 {L"Sombre",hx(0x18181A),hx(0x080809),hx(0x1F1F22),hx(0x2C2C30),hx(0x3A3A3F),hx(0xF5F5F6),hx(0xA6A6AD),hx(0xF1F1F3),hx(0x121214),hx(0xE2E2E6),hx(0xB4B4BB),hx(0x6E6E76),hx(0x55555C)},
 {L"Clair",hx(0xFFFFFF),hx(0xECECEF),hx(0xFFFFFF),hx(0xF3F3F5),hx(0xDADADF),hx(0x18181B),hx(0x5E5E67),hx(0x2E2E33),hx(0xFFFFFF),hx(0x8E8E98),hx(0x0C0C0E),hx(0xD3D3DA),hx(0xC9C9D1)},
 {L"Noël",hx(0x0A1A38),hx(0x1D4470),hx(0x154A38),hx(0x1E6049),hx(0x2F7A5E),hx(0xFFFBF2),hx(0xC9DCEB),hx(0xD9273A),hx(0xFFFFFF),hx(0xFFC857),hx(0xAE1828),hx(0xFFC857),hx(0xFFC857)}};
struct Voix { wstring id, nom; double hauteur=0, config=0, basses=0, volume=0, bruit=-50, clean=0; bool robot=false; int icone=0; bool perso=false; };
std::vector<Voix> gVoix;
wstring gId;     // dernière voix choisie, pour départager deux voix identiques
struct Curseur { const wchar_t *cle,*nom,*unite; double mini,maxi,pas; double Reglages::*val; };
const Curseur CUR[5]={{L"config",L"Effet config",L"%",0,100,5,&Reglages::config},{L"hauteur",L"Hauteur de la voix",L"demi-tons",-12,12,.5,&Reglages::hauteur},
                {L"basses",L"Basses",L"dB",-12,12,.5,&Reglages::basses},{L"volume",L"Volume",L"dB",-20,20,.5,&Reglages::volume},
                {L"bruit",L"Coupe-bruit",L"dB",-60,-20,1,&Reglages::bruit}};
enum { Z_FERMER=1,Z_REDUIRE,Z_REGLAGES,Z_START,Z_MICRO,Z_SORTIE,Z_CASQUE,Z_ECOUTE,Z_ACTIF,Z_NORMAL,Z_MAJ,Z_THEME,Z_AIDE=15,Z_GARDER=16,Z_EFFACER,Z_NOUVELLE,Z_DEFAUT,Z_VOIX=20,Z_CUR=40,Z_RECAL=46,Z_AUTO,Z_ITEM=50,Z_MAX=150 };
struct Zone { int id; Rf r; };
std::vector<Zone> gZones;
HWND gWnd; wstring gIni, gEtat; int gDpi=96, gTheme=2, gPage=0, gSurvol=0, gFocus=0, gTire=-1, gListe=0, gDefile=0;
int gChoix[3]={-1,-1,-1};                       // micro, sortie, casque
bool gSilence=false; int gCalib=-1; bool gSale=true, gFigeSale=true, gMarche=false, gEcoutes=false, gClavier=false, gAnime=true, gSuivi=false;
float gChaud[Z_MAX]={0}, gLueur=0, gNiv=0, gT=0; DWORD gAvant=0;
HDC gMem=0; DWORD *gPix=0,*gCouche=0,*gFondPix=0,*gCible=0; int gFondTheme=-1;
struct Flocon { float x,y,r,v,p; } gNeige[46];
const Theme& T() { return THEMES[gTheme]; }
int S(int v) { return MulDiv(v,gDpi,96); }
std::vector<Appareil>& table(int k) { return k==0?gMicros:gSorties; }
wstring nomChoix(int k) { auto& v=table(k); int i=gChoix[k]; return i>=0&&i<(int)v.size()?v[i].nom:L""; }
wstring lireIni(const wchar_t* k) { wchar_t b[512]; GetPrivateProfileStringW(L"MaVoix",k,L"",b,512,gIni.c_str()); return b; }
void ecrireIni(const wchar_t* k, const wstring& v) { WritePrivateProfileStringW(L"MaVoix",k,v.c_str(),gIni.c_str()); }
Color mel(Color a, Color b, float t) { auto f=[&](int x,int y){return (BYTE)(x+(y-x)*t);}; return Color(f(a.GetA(),b.GetA()),f(a.GetR(),b.GetR()),f(a.GetG(),b.GetG()),f(a.GetB(),b.GetB())); }
Color alpha(Color c, float a) { return Color((BYTE)(255*std::min(1.f,std::max(0.f,a))),c.GetR(),c.GetG(),c.GetB()); }

// ---- logique
void majEtat() {
    if (gMicros.empty()) { gEtat=L"Branche un micro pour commencer."; return; }
    wstring s=nomChoix(1);
    if (!estCable(s)) gEtat=gMarche?L"Tu t'entends dans ton casque.":L"Sans micro virtuel, l'effet s'entend seulement dans ton casque.";
    else if (!gMarche) gEtat=L"Appuie sur le bouton, puis parle.";
    else if (contient(s,L"voicemeeter")) gEtat=L"Active B1 dans VoiceMeeter, puis choisis « VoiceMeeter Output » dans Discord.";
    else gEtat=L"Dans Discord ou ton jeu, choisis le micro « CABLE Output ».";
}
void lireAppris() {      // le réglage Clean dépend du micro : un autre micro, on recommence
    gAppriseOk=false; if (lireIni(L"clean_micro")!=nomChoix(0)||nomChoix(0).empty()) return; wstring t=lireIni(L"clean_courbe"); const wchar_t* c=t.c_str(); wchar_t* f;
    for (int k=0;k<Clean::M;k++) { gAppris[k]=std::min(12.0,std::max(-12.0,wcstod(c,&f))); if (f==c) return; c=*f==L'|'?f+1:f; } gAppriseOk=true;
}
void garderAppris() { wstring t; for (int k=0;k<Clean::M;k++) { gAppris[k]=gMoteur->clean.gains[k]; wchar_t b[24]; swprintf(b,24,L"%.2f|",gAppris[k]); t+=b; } gAppriseOk=true; ecrireIni(L"clean_micro",nomChoix(0)); ecrireIni(L"clean_courbe",t); }
int calibrage() { return gMoteur&&gReglages.actif&&gReglages.clean>0&&gMoteur->clean.appris<Clean::UTILE?gMoteur->clean.appris*100/Clean::UTILE:-1; }
bool gAuDemarrage=false; int gAttente=0;      // lancé par Windows : fenêtre réduite, voix allumée dès que le micro est prêt
void demarrer(bool discret=false) {
    int m=gChoix[0], s=gChoix[1], c=gChoix[2];
    if (m<0||s<0) { if (!discret) MessageBoxW(gWnd,L"Il faut un micro et un casque branchés.",L"My Voice",MB_ICONWARNING); return; }
    lireAppris(); std::vector<Appareil*> v={&gSorties[s]};
    if (gEcoutes && c>=0 && c!=s) v.push_back(&gSorties[c]);
    ma_result e; gMarche=demarrerAudio(gMicros[m],v,e); majEtat();
    if (!gMarche&&!discret) {
        wstring t=L"Impossible d'ouvrir l'audio ("+large(ma_result_description(e))+L").\n\nVérifie que le micro est branché et autorisé dans Windows : Paramètres > Confidentialité et sécurité > Microphone.";
        MessageBoxW(gWnd,t.c_str(),L"My Voice",MB_ICONERROR);
    }
}
void arreter() { arreterAudio(); gMarche=false; majEtat(); }
int trouver(std::vector<Appareil>& v, const wstring& n) { for (int i=0;i<(int)v.size();i++) if (!n.empty()&&v[i].nom==n) return i; return -1; }
int parDefaut(std::vector<Appareil>& v) {   // jamais un câble : la voix tournerait en boucle
    int r=-1; for (int i=0;i<(int)v.size();i++) if (!estCable(v[i].nom)&&(r<0||v[i].defaut)) r=i;
    return r<0&&!v.empty()?0:r;
}
void appareils(const wstring& mic, const wstring& sor, const wstring& cas) {
    lister();
    gChoix[0]=trouver(gMicros,mic); if (gChoix[0]<0) gChoix[0]=parDefaut(gMicros);
    gChoix[2]=trouver(gSorties,cas); if (gChoix[2]<0) gChoix[2]=parDefaut(gSorties);
    gChoix[1]=estCable(sor)?trouver(gSorties,sor):-1;    // un câble installé depuis est pris tout seul
    for (const wchar_t* t:{L"cable input",L"voicemeeter"}) for (int i=0;i<(int)gSorties.size()&&gChoix[1]<0;i++) if (contient(gSorties[i].nom,t)) gChoix[1]=i;
    if (gChoix[1]<0) gChoix[1]=gChoix[2];
    majEtat();
}
void charger() {
    appareils(lireIni(L"micro"),lireIni(L"sortie"),lireIni(L"casque"));
    gReglages.actif=lireIni(L"actif")!=L"0"; wstring t=lireIni(L"theme"); if (!t.empty()) gTheme=std::min(2,std::max(0,_wtoi(t.c_str())));
}
void sauver() {
    ecrireIni(L"micro",nomChoix(0)); ecrireIni(L"sortie",nomChoix(1)); ecrireIni(L"casque",nomChoix(2));
    ecrireIni(L"actif",gReglages.actif?L"1":L"0"); ecrireIni(L"theme",std::to_wstring(gTheme)); ecrireIni(L"voix",gId);
}
// Réglages enregistrés par l'utilisateur, voix par voix. Sans entrée, la voix garde ses valeurs d'origine.
typedef std::array<double,5> Valeurs; std::map<wstring,Valeurs> gMods;
Valeurs valeurs(int i) { auto& v=gVoix[i]; auto m=gMods.find(v.id); return m!=gMods.end()?m->second:Valeurs{v.config,v.hauteur,v.basses,v.volume,v.bruit}; }
int choisie() { for (int i=0;i<(int)gVoix.size();i++) if (gVoix[i].id==gId) return i; return -1; }
bool modifiee() { int i=choisie(); if (i<0) return false; auto v=valeurs(i); for (int k=0;k<5;k++) if (std::fabs(gReglages.*CUR[k].val-v[k])>1e-6) return true; return false; }
void regler(int i, double v) { auto& c=CUR[i]; v=std::min(c.maxi,std::max(c.mini,std::round(v/c.pas)*c.pas)); gVerrou.prendre(); gReglages.*c.val=v; gReglages.actif=true; gVerrou.rendre(); }

bool voixActive(int i) { return gReglages.actif&&gVoix[i].id==gId; }
// ---- voix : liste officielle (voix.json) et voix perso
const char* VOIX_DEPART=
#include "voix_depart.h"
;
void dimensionner();
wstring champJson(const wstring& o, const wchar_t* cle) {
    wstring k=wstring(L"\"")+cle+L"\""; size_t p=o.find(k);
    for (;p!=wstring::npos;p=o.find(k,p+1)) { size_t q=o.find_first_not_of(L" \t\r\n",p+k.size()); if (q!=wstring::npos&&o[q]==L':') { p=q; break; } }     // une clé, pas une valeur
    if (p==wstring::npos) return L""; p=o.find_first_not_of(L" \t\r\n",p+1); if (p==wstring::npos) return L"";
    if (o[p]!=L'"') return o.substr(p,o.find_first_of(L",}\r\n",p)-p);
    wstring t; for (p++;p<o.size()&&o[p]!=L'"';p++) { if (o[p]==L'\\'&&p+1<o.size()) p++; t+=o[p]; } return t;
}
double borne(double v, double a, double b) { return v>=a?(v<=b?v:b):a; }
std::vector<Voix> lireVoix(const char* json) {
    std::vector<Voix> l; wstring t=large(json); size_t p=0;
    while ((p=t.find(L'{',p))!=wstring::npos && l.size()<9) {
        size_t f=t.find(L'}',p); if (f==wstring::npos) break; wstring o=t.substr(p,f-p+1); p=f; Voix v;
        auto n=[&](const wchar_t* k,double a,double b){ return borne(_wtof(champJson(o,k).c_str()),a,b); };
        v.id=champJson(o,L"id"); v.nom=champJson(o,L"nom").substr(0,24); v.hauteur=n(L"hauteur",-12,12); v.config=n(L"config",0,100); v.basses=n(L"basses",-12,12); v.volume=n(L"volume",-20,20); if (!champJson(o,L"bruit").empty()) v.bruit=n(L"bruit",-60,-20);
        v.clean=n(L"clean",0,100); v.robot=champJson(o,L"robot").substr(0,4)==L"true"; wstring i=champJson(o,L"icone");
        v.icone=i==L"onde"?3:i==L"demon"?4:i==L"robot"?5:i==L"clean"?7:i==L"config"?(v.hauteur<-2?1:v.hauteur>-1?2:0):6;
        if (!v.id.empty()&&!v.nom.empty()) l.push_back(v);
    }
    return l;
}
void mettreVoix(int i, bool allumer=true) {
    gId=gVoix[i].id; auto v=valeurs(i); gVerrou.prendre(); for (int k=0;k<5;k++) gReglages.*CUR[k].val=v[k]; gReglages.robot=gVoix[i].robot; gReglages.clean=gVoix[i].clean; if (allumer) gReglages.actif=true; gVerrou.rendre();
}
void oublierEssai() { int i=choisie(); if (i>=0&&modifiee()) mettreVoix(i,false); }       // pas enregistré : la voix revient comme avant
void garderMod(const wstring& id) {
    auto m=gMods.find(id); wchar_t t[128]; if (m==gMods.end()) { WritePrivateProfileStringW(L"MaVoix",(L"mod_"+id).c_str(),0,gIni.c_str()); return; }
    auto& v=m->second; swprintf(t,128,L"%g|%g|%g|%g|%g",v[0],v[1],v[2],v[3],v[4]); ecrireIni((L"mod_"+id).c_str(),t);
}
void lireMods() { for (auto& v:gVoix) if (!gMods.count(v.id)) { Valeurs m; if (swscanf(lireIni((L"mod_"+v.id).c_str()).c_str(),L"%lf|%lf|%lf|%lf|%lf",&m[0],&m[1],&m[2],&m[3],&m[4])==5) { for (int k=0;k<5;k++) m[k]=std::min(CUR[k].maxi,std::max(CUR[k].mini,m[k])); gMods[v.id]=m; } } }
void enregistrer() { if (!modifiee()) return; Valeurs v; for (int k=0;k<5;k++) v[k]=gReglages.*CUR[k].val; gMods[gId]=v; garderMod(gId); }
void parDefautVoix() { int i=choisie(); if (i<0) return; gMods.erase(gId); garderMod(gId); mettreVoix(i,false); }
std::vector<Voix> persos() { std::vector<Voix> l; for (auto& v:gVoix) if (v.perso) l.push_back(v); return l; }
void garderPersos() {
    auto l=persos(); for (int i=0;i<3;i++) { wchar_t k[16], t[128]=L""; swprintf(k,16,L"perso%d",i+1);
        if (i<(int)l.size()) swprintf(t,128,L"%ls|%g|%g|%g|%g|%d|%g|%ls|%g",l[i].nom.c_str(),l[i].hauteur,l[i].config,l[i].basses,l[i].volume,(int)l[i].robot,l[i].bruit,l[i].id.c_str(),l[i].clean); ecrireIni(k,t); }
}
// Ordre choisi en glissant les cartes ; une voix nouvelle arrive à la fin.
void ranger() {
    wstring o=L","+lireIni(L"ordre")+L","; if (o.size()<3) return;
    auto rang=[&](const Voix& v){ size_t p=o.find(L","+v.id+L","); return p==wstring::npos?(size_t)1<<30:p; };
    std::stable_sort(gVoix.begin(),gVoix.end(),[&](const Voix& a,const Voix& b){ return rang(a)<rang(b); });
}
void garderOrdre() { wstring o; for (auto& v:gVoix) o+=(o.empty()?L"":L",")+v.id; ecrireIni(L"ordre",o); }
int gPris=-1; bool gGlisse=false; float gPx=0,gPy=0,gSx=0,gSy=0,gLeve=0; std::vector<Voix> gAvantGlisse; std::map<wstring,PointF> gPlace;
Rf fente(int i) { return Rf(24+(i%3)*140,380+(i/3)*72,132,64); }
void lacher(bool annuler) {
    if (gPris<0) return; gPris=-1; if (gGlisse) { if (annuler) gVoix=gAvantGlisse; else garderOrdre(); } gGlisse=false; gSale=true; SetTimer(gWnd,1,33,0); if (GetCapture()==gWnd) ReleaseCapture();
}
void glisser(float x, float y) {
    gSx=x; gSy=y; if (!gGlisse) { if (std::hypot(x-gPx,y-gPy)<6) return; gGlisse=true; gAvantGlisse=gVoix; SetTimer(gWnd,1,16,0); }
    int n=(int)gVoix.size(), best=gPris; float d=1e9f;
    for (int i=0;i<n;i++) { Rf f=fente(i); float e=std::hypot(x-(f.X+66),y-(f.Y+32)); if (e<d) { d=e; best=i; } }
    if (best!=gPris&&d<70) { Voix v=gVoix[gPris]; gVoix.erase(gVoix.begin()+gPris); gVoix.insert(gVoix.begin()+best,v); gPris=best; }
}
bool animerCartes(float d) {      // les cartes glissent vers leur case au lieu de sauter
    bool b=false; float k=gAnime?std::min(1.f,d*16):1;
    for (int i=0;i<(int)gVoix.size();i++) {
        Rf f=fente(i); PointF t(f.X,f.Y); auto p=gPlace.find(gVoix[i].id); if (p==gPlace.end()) { gPlace[gVoix[i].id]=t; continue; }
        float q=k; if (gGlisse&&i==gPris) { t=PointF(gSx-66,gSy-32); q=gAnime?std::min(1.f,d*30):1; }
        float dx=t.X-p->second.X, dy=t.Y-p->second.Y; if (std::fabs(dx)+std::fabs(dy)>.3f) { p->second.X+=dx*q; p->second.Y+=dy*q; b=true; } else p->second=t;
    }
    float l=gGlisse?1:0; if (std::fabs(l-gLeve)>.01f) { gLeve+=(l-gLeve)*k; b=true; } else gLeve=l;
    return b||gGlisse;
}
void poserVoix(std::vector<Voix> l) {          // nouvelle liste reçue : ce que tu as enregistré ou es en train de régler ne bouge pas
    lacher(true); bool essai=modifiee(); auto p=persos(); gVoix=l; for (auto& v:p) gVoix.push_back(v);
    ranger(); lireMods(); int i=choisie(); if (i<0) mettreVoix(0,false); else if (!essai) mettreVoix(i,false);
    dimensionner();
}
void chargerVoix() {
    gVoix=lireVoix(VOIX_DEPART); gId=lireIni(L"voix");
    for (int i=1;i<=3;i++) { wchar_t k[16]; swprintf(k,16,L"perso%d",i); wstring t=lireIni(k); size_t b=t.find(L'|'); if (b==wstring::npos) continue;
        Voix v; int rob=0; wchar_t id[16]=L""; v.nom=t.substr(0,b); if (swscanf(t.c_str()+b+1,L"%lf|%lf|%lf|%lf|%d|%lf|%15l[^|]|%lf",&v.hauteur,&v.config,&v.basses,&v.volume,&rob,&v.bruit,id,&v.clean)<5) continue;
        v.robot=rob; v.perso=true; v.icone=6; v.id=*id?id:k; gVoix.push_back(v); }
    ranger(); lireMods();
    if (lireIni(L"mods")!=L"10") {      // les voix d'origine ont été refaites : l'ancien « Effet config » enregistré par-dessus les gonflait en basses
        for (auto& v:gVoix) { auto m=gMods.find(v.id); if (!v.perso&&v.id!=L"clean"&&m!=gMods.end()&&m->second[0]>0) { gMods.erase(m); garderMod(v.id); } } ecrireIni(L"mods",L"10");
    }
    mettreVoix(std::max(0,choisie()),false);
}
void garderVoix() {
    auto l=persos(); if (l.size()>=3) { MessageBoxW(gWnd,L"Tu as déjà 3 voix perso. Choisis-en une et supprime-la pour faire de la place.",L"My Voice",MB_ICONINFORMATION); return; }
    int n=1; for (bool pris=true;pris;) { pris=false; for (auto& v:l) if (v.nom==L"Perso "+std::to_wstring(n)) { pris=true; n++; break; } }
    Voix v; auto& r=gReglages; v.hauteur=r.hauteur; v.config=r.config; v.basses=r.basses; v.volume=r.volume; v.robot=r.robot; v.bruit=r.bruit; v.clean=r.clean; v.perso=true; v.icone=6; v.nom=L"Perso "+std::to_wstring(n); v.id=L"perso"+std::to_wstring(n);
    gId=v.id; gVoix.push_back(v); garderPersos(); dimensionner(); gPage=0;
}
int persoActive() { int i=choisie(); return i>=0&&gVoix[i].perso?i:-1; }

// ---- mises à jour : un fil à part regarde GitHub toutes les minutes
const UINT WM_VOIX=WM_APP+1, WM_MAJ=WM_APP+2, WM_QUITTER=WM_APP+3, WM_ICONE=WM_APP+4; bool gMajPrete=false; HANDLE gMutex=0; ULONGLONG gDebut=0;
bool telecharger(const wchar_t* fichier, std::string& r) {
    r.clear(); bool ok=false; HINTERNET s=WinHttpOpen(L"MyVoice",WINHTTP_ACCESS_TYPE_AUTOMATIC_PROXY,0,0,0); if (!s) return false;
    WinHttpSetTimeouts(s,8000,8000,8000,20000); HINTERNET c=WinHttpConnect(s,HOTE,PORT,0);
    wstring u=wstring(CHEMIN)+fichier+L"?t="+std::to_wstring(GetTickCount64());
    HINTERNET q=c?WinHttpOpenRequest(c,L"GET",u.c_str(),0,0,0,PORT==443?WINHTTP_FLAG_SECURE:0):0; DWORD st=0,n=sizeof st;
    if (q&&WinHttpSendRequest(q,0,0,0,0,0,0)&&WinHttpReceiveResponse(q,0)&&WinHttpQueryHeaders(q,WINHTTP_QUERY_STATUS_CODE|WINHTTP_QUERY_FLAG_NUMBER,0,&st,&n,0)&&st==200) {
        char b[16384]; ok=true; for (;;) { if (!WinHttpReadData(q,b,sizeof b,&n)) { ok=false; break; } if (!n) break; r.append(b,n); if (r.size()>32<<20) { ok=false; break; } }
    }
    if (q) WinHttpCloseHandle(q); if (c) WinHttpCloseHandle(c); WinHttpCloseHandle(s); return ok;
}
wstring empreinte(const std::string& d) {
    BCRYPT_ALG_HANDLE a; BYTE h[32]; wstring t; if (BCryptOpenAlgorithmProvider(&a,BCRYPT_SHA256_ALGORITHM,0,0)) return t; BCRYPT_HASH_HANDLE x;
    if (!BCryptCreateHash(a,&x,0,0,0,0,0)) { BCryptHashData(x,(PUCHAR)d.data(),(ULONG)d.size(),0); if (!BCryptFinishHash(x,h,32,0)) for (BYTE b:h) { wchar_t c[3]; swprintf(c,3,L"%02x",b); t+=c; } BCryptDestroyHash(x); }
    BCryptCloseAlgorithmProvider(a,0); return t;
}
wstring monChemin() { wchar_t p[MAX_PATH]; GetModuleFileNameW(0,p,MAX_PATH); return p; }
bool ecrireFichier(const wstring& f, const std::string& d) { HANDLE h=CreateFileW(f.c_str(),GENERIC_WRITE,0,0,CREATE_ALWAYS,0,0); if (h==INVALID_HANDLE_VALUE) return false; DWORD n=0; bool ok=WriteFile(h,d.data(),(DWORD)d.size(),&n,0)&&n==d.size(); CloseHandle(h); return ok; }
DWORD WINAPI filMaj(void*) {
    std::string avant; bool prete=false;
    for (;;) {
        std::string d;
        if (telecharger(L"voix.json",d)&&d!=avant) { avant=d; auto* l=new std::vector<Voix>(lireVoix(d.c_str())); if (l->empty()||!PostMessageW(gWnd,WM_VOIX,0,(LPARAM)l)) delete l; }
        if (!prete&&telecharger(L"version.json",d)) {
            wstring j=large(d.c_str()), sha=champJson(j,L"sha256"); int v=_wtoi(champJson(j,L"version").c_str()); std::string exe;
            if (v>VERSION&&sha.size()==64&&telecharger(L"MyVoice.exe",exe)&&empreinte(exe)==sha&&ecrireFichier(monChemin()+L".new",exe)) { prete=true; PostMessageW(gWnd,WM_MAJ,v,0); }
        }
        Sleep(ATTENTE);
    }
}
void sauver();
bool cachee() { return IsIconic(gWnd)||!IsWindowVisible(gWnd); }
void retirerIcone();
bool lancer(const wstring& exe, const wchar_t* arg) { wstring c=L"\""+exe+L"\" "+arg; STARTUPINFOW s={sizeof s}; PROCESS_INFORMATION p; if (!CreateProcessW(exe.c_str(),&c[0],0,0,0,0,0,0,&s,&p)) return false; CloseHandle(p.hThread); CloseHandle(p.hProcess); return true; }
void appliquerMaj() {
    wstring m=monChemin(); bool marche=gMarche; DeleteFileW((m+L".old").c_str());
    if (!MoveFileW(m.c_str(),(m+L".old").c_str())) { gMajPrete=false; return; }
    if (!MoveFileW((m+L".new").c_str(),m.c_str())) { MoveFileW((m+L".old").c_str(),m.c_str()); gMajPrete=false; return; }
    sauver(); arreterAudio(); if (gMutex) CloseHandle(gMutex); gMutex=0; lancer(m,IsWindowVisible(gWnd)==0?L"/demarrage":marche?L"/marche":L""); retirerIcone(); ExitProcess(0);
}

// ---- installation : une copie dans le dossier de l'utilisateur, des raccourcis, et de quoi désinstaller
const wchar_t* CLE=L"Software\\Microsoft\\Windows\\CurrentVersion\\Uninstall\\MyVoice";
wstring dossier(int id) { wchar_t p[MAX_PATH]=L""; SHGetFolderPathW(0,id,0,0,p); return p; }
wstring cheminInstalle() { return dossier(CSIDL_LOCAL_APPDATA)+L"\\MyVoice\\MyVoice.exe"; }
void raccourci(const wstring& lnk, const wstring& exe) {
    IShellLinkW* l=0; if (FAILED(CoCreateInstance(CLSID_ShellLink,0,CLSCTX_INPROC_SERVER,IID_IShellLinkW,(void**)&l))) return;
    l->SetPath(exe.c_str()); l->SetDescription(L"Modificateur de voix"); IPersistFile* f=0; if (SUCCEEDED(l->QueryInterface(IID_IPersistFile,(void**)&f))) { f->Save(lnk.c_str(),1); f->Release(); } l->Release();
}
const wchar_t* CLE_AUTO=L"Software\\Microsoft\\Windows\\CurrentVersion\\Run"; bool gAuto=false;
bool lireAuto() { return RegGetValueW(HKEY_CURRENT_USER,CLE_AUTO,L"MyVoice",RRF_RT_REG_SZ,0,0,0)==ERROR_SUCCESS; }
void mettreAuto(bool oui) {
    if (oui) { wstring v=L"\""+monChemin()+L"\" /demarrage"; RegSetKeyValueW(HKEY_CURRENT_USER,CLE_AUTO,L"MyVoice",REG_SZ,v.c_str(),(DWORD)(v.size()+1)*2); }
    else RegDeleteKeyValueW(HKEY_CURRENT_USER,CLE_AUTO,L"MyVoice");
    gAuto=lireAuto();
}
void attendreMicro() {      // au démarrage de Windows, le casque peut mettre quelques secondes à arriver
    static wstring mic=lireIni(L"micro"), sor=lireIni(L"sortie"), cas=lireIni(L"casque"); static int essais=0;
    appareils(mic,sor,cas); gSale=true; bool la=mic.empty()||(nomChoix(0)==mic&&(!estCable(sor)||nomChoix(1)==sor));
    if (la||++essais>=30) demarrer(true);
    if (gMarche||essais>=30) gAttente=0; else gAttente=60;
}
bool installer() {
    wstring d=cheminInstalle(); CreateDirectoryW((dossier(CSIDL_LOCAL_APPDATA)+L"\\MyVoice").c_str(),0); DeleteFileW((d+L".old").c_str()); MoveFileW(d.c_str(),(d+L".old").c_str());
    if (!CopyFileW(monChemin().c_str(),d.c_str(),0)) { MoveFileW((d+L".old").c_str(),d.c_str()); return false; }
    DeleteFileW((d+L":Zone.Identifier").c_str()); CoInitialize(0); raccourci(dossier(CSIDL_DESKTOPDIRECTORY)+L"\\My Voice.lnk",d); raccourci(dossier(CSIDL_PROGRAMS)+L"\\My Voice.lnk",d);
    HKEY k; if (!RegCreateKeyExW(HKEY_CURRENT_USER,CLE,0,0,0,KEY_WRITE,0,&k,0)) {
        auto t=[&](const wchar_t* n,const wstring& v){ RegSetValueExW(k,n,0,REG_SZ,(const BYTE*)v.c_str(),(DWORD)(v.size()+1)*2); };
        t(L"DisplayName",L"My Voice"); t(L"DisplayIcon",d); t(L"UninstallString",L"\""+d+L"\" /desinstaller"); DWORD u=1; RegSetValueExW(k,L"NoModify",0,REG_DWORD,(BYTE*)&u,4); RegSetValueExW(k,L"NoRepair",0,REG_DWORD,(BYTE*)&u,4); RegCloseKey(k); }
    return true;
}
void desinstaller() {
    if (MessageBoxW(0,L"Désinstaller My Voice de ce PC ?",L"My Voice",MB_YESNO|MB_ICONQUESTION)!=IDYES) return;
    HWND w=FindWindowW(L"MyVoice",0); if (w) { SendMessageTimeoutW(w,WM_QUITTER,0,0,SMTO_ABORTIFHUNG,3000,0); Sleep(500); }
    DeleteFileW((dossier(CSIDL_DESKTOPDIRECTORY)+L"\\My Voice.lnk").c_str()); DeleteFileW((dossier(CSIDL_PROGRAMS)+L"\\My Voice.lnk").c_str()); RegDeleteKeyW(HKEY_CURRENT_USER,CLE); mettreAuto(false);
    wstring d=cheminInstalle(), dir=dossier(CSIDL_LOCAL_APPDATA)+L"\\MyVoice"; DeleteFileW((d+L".old").c_str()); DeleteFileW((d+L".new").c_str());
    wstring c=L"cmd.exe /c ping -n 3 127.0.0.1 >nul & del \""+d+L"\" & rmdir \""+dir+L"\""; STARTUPINFOW s={sizeof s}; PROCESS_INFORMATION p; if (CreateProcessW(0,&c[0],0,0,0,CREATE_NO_WINDOW,0,0,&s,&p)) { CloseHandle(p.hThread); CloseHandle(p.hProcess); }
    MessageBoxW(0,L"My Voice est désinstallé.",L"My Voice",MB_ICONINFORMATION);
}

// ---- placement
Rf champListe(int id) { return id==Z_MICRO?Rf(24,322,412,42):id==Z_SORTIE?Rf(24,108,412,42):Rf(24,182,412,42); }
const int VUS=6;
void placer() {
    gZones.clear();
    auto z=[](int id,float x,float y,float l,float h){ gZones.push_back({id,Rf(x,y,l,h)}); };
    z(Z_FERMER,418,9,30,30); z(Z_REDUIRE,384,9,30,30); z(Z_REGLAGES,340,9,30,30); if (gMajPrete) z(Z_MAJ,204,9,124,30);
    if (gListe) {
        gZones.clear(); Rf c=champListe(gListe); int n=(int)table(gListe-Z_MICRO).size();
        for (int i=0;i<std::min(n,VUS);i++) z(Z_ITEM+i+gDefile,c.X+5,c.Y+c.Height+11+i*38,c.Width-10,38);
        return;
    }
    if (gPage==0) {
        z(Z_START,172,98,116,116); z(Z_MICRO,24,322,412,42);
        for (int i=0;i<(int)gVoix.size();i++) z(Z_VOIX+i,24+(i%3)*140,380+(i/3)*72,132,64);
        z(Z_NORMAL,24,524+gBas,412,42); z(Z_ECOUTE,24,578+gBas,412,36); for (int i=0;i<3;i++) z(Z_THEME+(i+2)%3,28+i*136,680+gBas,132,34); z(Z_AIDE,24,624+gBas,412,40);
    } else if (gPage==1) {
        z(Z_SORTIE,24,108,412,42); z(Z_CASQUE,24,182,412,42);
        for (int i=0;i<5;i++) z(Z_CUR+i,24,244+i*61,412,50);
        z(Z_ACTIF,24,562,412,36); z(Z_GARDER,24,602,202,38); z(Z_DEFAUT,234,602,202,38); bool rc=gReglages.clean>0&&persoActive()<0; z(Z_NOUVELLE,24,646,persoActive()>=0||rc?202:412,34); if (rc) z(Z_RECAL,234,646,202,34); z(Z_AUTO,24,688,412,36); if (persoActive()>=0) z(Z_EFFACER,234,646,202,34);
    }
}
int sous(float x, float y) { for (auto& z:gZones) if (z.r.Contains(x,y)) return z.id; return 0; }
Rf zone(int id) { for (auto& z:gZones) if (z.id==id) return z.r; return Rf(); }

// ---- dessin
void arrondi(GraphicsPath& p, Rf r, float d) { d=std::min(d,std::min(r.Width,r.Height)); p.AddArc(r.X,r.Y,d,d,180,90); p.AddArc(r.GetRight()-d,r.Y,d,d,270,90); p.AddArc(r.GetRight()-d,r.GetBottom()-d,d,d,0,90); p.AddArc(r.X,r.GetBottom()-d,d,d,90,90); p.CloseFigure(); }
void boite(Graphics& g, Rf r, float d, Color fond, Color bord) { GraphicsPath p; arrondi(p,r,d); SolidBrush b(fond); g.FillPath(&b,&p); if (bord.GetA()) { Pen n(bord,1); g.DrawPath(&n,&p); } }
inline int trame(int x, int y) { static const BYTE m[16]={0,8,2,10,12,4,14,6,3,11,1,9,15,7,13,5}; return m[(y&3)*4+(x&3)]*16; }   // évite les paliers dans les dégradés
void halo(Graphics& g, float x, float y, float r, Color c, float a) {
    if (a<=.01f) return;
    g.Flush(FlushIntentionSync); float k=gDpi/96.f; x*=k; y*=k; r*=k; int W=S(LARG), H=S(HAUT), cr=c.GetR(), cg=c.GetG(), cb=c.GetB();
    for (int j=std::max(0,(int)(y-r));j<std::min(H,(int)(y+r)+1);j++) for (int i=std::max(0,(int)(x-r));i<std::min(W,(int)(x+r)+1);i++) {
        float d=1-((i-x)*(i-x)+(j-y)*(j-y))/(r*r); if (d<=0) continue;
        int w=(int)(std::min(1.f,a*d*d*d)*256), t=trame(i,j); DWORD& p=gCible[j*W+i]; int A=p>>24, R=p>>16&255, G=p>>8&255, B=p&255;
        p=(DWORD)((A*256+(255-A)*w+(A==255?0:t))>>8)<<24|((R*256+(cr-R)*w+t)>>8)<<16|((G*256+(cg-G)*w+t)>>8)<<8|((B*256+(cb-B)*w+t)>>8);
    }
}
void ecrire(Graphics& g, const wstring& s, Rf r, float t, Color c, bool gras=false, int h=0, int v=1, bool lignes=false) {
    static FontFamily fn(L"Segoe UI"), fg(L"Segoe UI Semibold"); static bool on=fn.IsAvailable(), og=fg.IsAvailable();
    const FontFamily* ff=gras&&og?&fg:on?&fn:FontFamily::GenericSansSerif();
    Font f(ff,t,gras&&!og?FontStyleBold:FontStyleRegular,UnitPixel); SolidBrush b(c);
    StringFormat m(StringFormat::GenericTypographic()); m.SetAlignment((StringAlignment)h); m.SetLineAlignment((StringAlignment)v);
    m.SetTrimming(StringTrimmingEllipsisCharacter); m.SetFormatFlags(lignes?0:StringFormatFlagsNoWrap); g.DrawString(s.c_str(),-1,&f,r,&m,&b);
}
void trait(Graphics& g, Color c, float e, std::initializer_list<PointF> p) { Pen n(c,e); n.SetStartCap(LineCapRound); n.SetEndCap(LineCapRound); n.SetLineJoin(LineJoinRound); g.DrawLines(&n,p.begin(),(INT)p.size()); }
void icone(Graphics& g, int i, float x, float y, Color c) {   // centrée sur x,y
    SolidBrush b(c); Pen n(c,2); n.SetStartCap(LineCapRound); n.SetEndCap(LineCapRound); n.SetLineJoin(LineJoinRound);
    if (i<3) {                    // la forme du son : basses, creux, aigus
        const float h[3][5]={{18,14,4,6,12},{20,18,5,4,8},{12,10,6,7,9}};
        for (int k=0;k<5;k++) { GraphicsPath p; arrondi(p,Rf(x-13+k*5.5f,y+10-h[i][k],3.6f,h[i][k]),3.6f); g.FillPath(&b,&p); }
    } else if (i==3) { PointF p[7]={{x-13,y},{x-9,y-13},{x-5,y-13},{x,y},{x+5,y+13},{x+9,y+13},{x+13,y}}; g.DrawBeziers(&n,p,7); }
    else if (i==4) {
        PointF a[7]={{x-8,y-3},{x-12,y-5},{x-12,y-9},{x-10,y-12},{x-9,y-8},{x-6,y-7},{x-4,y-7}}, d[7]; for (int k=0;k<7;k++) d[k]=PointF(2*x-a[k].X,a[k].Y);
        GraphicsPath p; p.AddBeziers(a,7); p.CloseFigure(); g.FillPath(&b,&p); GraphicsPath q; q.AddBeziers(d,7); q.CloseFigure(); g.FillPath(&b,&q);
        g.DrawEllipse(&n,x-9,y-8,18.f,18.f); g.FillEllipse(&b,x-5.5f,y-2,3.6f,3.6f); g.FillEllipse(&b,x+1.9f,y-2,3.6f,3.6f); g.DrawArc(&n,x-4.5f,y-1,9.f,8.f,25,130);
    } else if (i==7) { auto e=[&](float cx,float cy,float r){ PointF p[8]; for (int k=0;k<8;k++) { float a=k*(float)PI/4, q=k%2?r*.3f:r; p[k]=PointF(cx+q*std::sin(a),cy-q*std::cos(a)); } g.FillPolygon(&b,p,8); }; e(x-2,y+1,12); e(x+10,y-8,5); }
    else if (i==6) { g.DrawEllipse(&n,x-5,y-12,10.f,10.f); g.DrawArc(&n,x-10,y+1,20.f,18.f,180,180); }
    else {
        GraphicsPath p; arrondi(p,Rf(x-10,y-6,20,16),7); g.DrawPath(&n,&p); g.FillEllipse(&b,x-6,y-1,4.f,4.f); g.FillEllipse(&b,x+2,y-1,4.f,4.f);
        g.DrawLine(&n,x-3,y+6,x+3,y+6); g.DrawLine(&n,x,y-6,x,y-10); g.FillEllipse(&b,x-2,y-13,4.f,4.f);
    }
}
void interrupteur(Graphics& g, int id, const wchar_t* t, bool on) {
    Rf r=id==Z_AUTO?Rf(24,688,412,36):id==Z_ECOUTE?Rf(24,578+gBas,412,36):Rf(24,562,412,36); ecrire(g,t,Rf(r.X+2,r.Y,r.Width-60,r.Height),14.5f,T().texte);
    Rf s(r.GetRight()-46,r.Y+r.Height/2-12,44,24); boite(g,s,24,on?T().accent:mel(T().carte,T().survol,gChaud[id]),on?T().accent:T().doux);
    SolidBrush b(on?T().surAccent:T().doux); g.FillEllipse(&b,on?s.X+23:s.X+4,s.Y+4,16.f,16.f);
}
void ombre(Graphics& g, Rf r, float d) { if (gTheme!=1) return; for (int k=4;k>0;k--) { Rf o=r; o.Offset(0,3); o.Inflate(k*1.5f,k*1.5f); boite(g,o,d+k*3.f,Color(9,20,20,28),Color(0,0,0,0)); } }
void plein(Graphics& g, Rf r, float d) { GraphicsPath p; arrondi(p,r,d); LinearGradientBrush b(PointF(0,r.Y-1),PointF(0,r.GetBottom()+1),T().accent,T().accent2); g.FillPath(&b,&p); Pen n(mel(T().accent,hx(0xFFFFFF),.28f),1); g.DrawPath(&n,&p); }
void neigeSur(Graphics& g, Rf r, int graine);
void champ(Graphics& g, int id, const wchar_t* titre) {
    Rf r=champListe(id); int k=id-Z_MICRO;
    ecrire(g,titre,Rf(r.X+2,r.Y-22,300,18),13,T().doux);
    ombre(g,r,16); boite(g,r,16,mel(T().carte,T().survol,gChaud[id]),gListe==id?T().accent:T().bord);
    if (id==Z_MICRO) neigeSur(g,r,3); wstring n=nomChoix(k); ecrire(g,n.empty()?L"Aucun appareil trouvé":n,Rf(r.X+16+(id==Z_MICRO?54:0),r.Y,r.Width-56-(id==Z_MICRO?54:0),r.Height),14.5f,T().texte);
    if (id==Z_MICRO) ecrire(g,L"Micro",Rf(r.X+16,r.Y,50,r.Height),14.5f,T().doux);
    float x=r.GetRight()-22, y=r.Y+21; trait(g,T().doux,2,{{x-5,y-2},{x,y+3},{x+5,y-2}});
}
// ---- Noël : sapins, cadeaux, bonhomme de neige, traîneau et Père Noël
void rond(Graphics& g, Color c, float x, float y, float rx, float ry) { SolidBrush b(c); g.FillEllipse(&b,x-rx,y-ry,2*rx,2*ry); }
void sapinLoin(Graphics& g, float x, float y, float h) { SolidBrush b(hx(0x1B3A60)); for (int k=0;k<3;k++) { float l=h*(.16f+.08f*k), t=y-h+k*h*.26f; PointF p[3]={{x,t},{x-l,t+h*.48f},{x+l,t+h*.48f}}; g.FillPolygon(&b,p,3); } }
void sapin(Graphics& g, float x, float y, float h, bool lampes) {
    SolidBrush tronc(hx(0x4A2E1E)); g.FillRectangle(&tronc,x-h*.05f,y-h*.1f,h*.1f,h*.12f);
    for (int k=2;k>=0;k--) {      // trois étages, chacun avec sa neige
        float l=h*(.19f+.1f*k), t=y-h+k*h*.25f, b=t+h*.42f; Color c=mel(hx(0x1F7A50),hx(0x0F4D36),k*.3f);
        GraphicsPath p; p.AddBezier(x,t,x-l*.25f,t+h*.2f,x-l*.6f,b-h*.06f,x-l,b); p.AddBezier(x-l,b,x-l*.5f,b+h*.05f,x+l*.5f,b+h*.05f,x+l,b); p.AddBezier(x+l,b,x+l*.6f,b-h*.06f,x+l*.25f,t+h*.2f,x,t); SolidBrush s(c); g.FillPath(&s,&p);
        GraphicsPath n; float m=t+h*.17f; n.AddBezier(x,t-1,x-l*.18f,t+h*.1f,x-l*.35f,m-h*.02f,x-l*.52f,m+h*.05f); n.AddBezier(x-l*.52f,m+h*.05f,x-l*.2f,m+h*.01f,x-l*.12f,m+h*.09f,x,m+h*.02f); n.AddBezier(x,m+h*.02f,x+l*.12f,m+h*.09f,x+l*.2f,m+h*.01f,x+l*.52f,m+h*.05f); n.AddBezier(x+l*.52f,m+h*.05f,x+l*.35f,m-h*.02f,x+l*.18f,t+h*.1f,x,t-1); SolidBrush w(hx(0xF4F9FF,240)); g.FillPath(&w,&n);
    }
    if (!lampes) return;
    const unsigned C[4]={0xFF4D5E,0xFFC857,0x6FD3FF,0xFFF3D6}; const float q[7][2]={{-.12f,.36f},{.13f,.40f},{-.02f,.52f},{-.2f,.62f},{.2f,.66f},{.02f,.76f},{-.24f,.86f}};
    for (int k=0;k<7;k++) { float lx=x+q[k][0]*h, ly=y-h+q[k][1]*h; halo(g,lx,ly,h*.075f,hx(C[k%4]),.7f); rond(g,hx(C[k%4]),lx,ly,h*.024f,h*.024f); }
    PointF e[10]; for (int k=0;k<10;k++) { float a=k*(float)PI/5, d=(k%2?.035f:.085f)*h; e[k]=PointF(x+d*std::sin(a),y-h-d*.4f-d*std::cos(a)); } halo(g,x,y-h,h*.2f,hx(0xFFD76A),.6f); SolidBrush o(hx(0xFFD76A)); g.FillPolygon(&o,e,10);
}
void cadeau(Graphics& g, float x, float y, float c, unsigned boiteC, unsigned ruban) {
    SolidBrush b(hx(boiteC)), r(hx(ruban)); g.FillRectangle(&b,x,y-c,c,c); SolidBrush o(hx(0,40)); g.FillRectangle(&o,x,y-c*.8f,c,1.5f); g.FillRectangle(&r,x+c*.4f,y-c,c*.2f,c); g.FillRectangle(&r,x-1,y-c-1,c+2,c*.2f);
    Pen n(hx(ruban),c*.11f); g.DrawEllipse(&n,x+c*.18f,y-c*1.34f,c*.3f,c*.26f); g.DrawEllipse(&n,x+c*.52f,y-c*1.34f,c*.3f,c*.26f);
}
void bonhomme(Graphics& g, float x, float y, float h) {
    rond(g,hx(0xD5E3F0),x+1,y-h*.24f,h*.27f,h*.25f); rond(g,hx(0xFAFCFF),x-1,y-h*.25f,h*.26f,h*.25f); rond(g,hx(0xFAFCFF),x,y-h*.62f,h*.18f,h*.18f);
    Pen e(hx(0xD9273A),h*.07f); g.DrawLine(&e,x-h*.14f,y-h*.47f,x+h*.14f,y-h*.47f); g.DrawLine(&e,x+h*.09f,y-h*.47f,x+h*.12f,y-h*.3f);
    Color n=hx(0x1A1F2B); rond(g,n,x-h*.06f,y-h*.66f,h*.022f,h*.022f); rond(g,n,x+h*.06f,y-h*.66f,h*.022f,h*.022f); PointF c[3]={{x,y-h*.62f},{x+h*.17f,y-h*.58f},{x,y-h*.57f}}; SolidBrush o(hx(0xFF8A2B)); g.FillPolygon(&o,c,3);
    SolidBrush k(n); g.FillRectangle(&k,x-h*.18f,y-h*.79f,h*.36f,h*.04f); g.FillRectangle(&k,x-h*.11f,y-h,h*.22f,h*.22f); SolidBrush q(hx(0xD9273A)); g.FillRectangle(&q,x-h*.11f,y-h*.84f,h*.22f,h*.045f);
}
void decorNoel(Graphics& g) {
    for (int k=0;k<60;k++) { float a=(k*37%100)/100.f; halo(g,(float)(k*97%LARG),(float)((k*151+30)%(gPage?HAUT:235)),1.4f+a*1.7f,hx(0xFFFFFF),.25f+.5f*a); }
    auto sol=[&](float y0, float creux, Color haut, Color bas){ PointF p[7]={{-5,y0+4},{70,y0-creux},{130,y0+2},{230,y0+creux},{330,y0+2},{390,y0-creux},{465,y0+4}}; GraphicsPath q; q.AddBeziers(p,7); q.AddLine(PointF(465,y0),PointF(465,HAUT+5.f)); q.AddLine(PointF(465,HAUT+5.f),PointF(-5,HAUT+5.f)); q.CloseFigure(); LinearGradientBrush b(PointF(0,y0-creux-2),PointF(0,HAUT+6.f),haut,bas); g.FillPath(&b,&q); };
    if (gPage==0) {
        halo(g,398,112,90,hx(0xFFF1C9),.45f); rond(g,hx(0xFFF6DC),398,112,21,21); rond(g,hx(0xEFE0B8),391,107,4.5f,4); rond(g,hx(0xEFE0B8),404,117,3.5f,3); rond(g,hx(0xEFE0B8),402,102,2.5f,2.2f);
        for (int k=0;k<9;k++) sapinLoin(g,k*58-6.f,232.f+(k%2)*4,34.f+(k*7%5)*5);
        sol(236,9,hx(0x33608C),hx(0x122C4E)); sapin(g,42,246,112,true); sapin(g,96,240,64,false); sapin(g,424,246,96,true); sapin(g,374,240,58,false);
        cadeau(g,62,250,17,0xD9273A,0xFFD76A); cadeau(g,81,252,13,0x2F9E6E,0xFFFFFF); bonhomme(g,350,250,46);
    } else { float b=(float)HAUT; sol(b-44,8,hx(0x4B7BA8),hx(0x1D4470)); if (gPage==2||gBas>0) { sapin(g,40,b-12,gPage==1?66:92,true); sapin(g,88,b-10,gPage==1?42:56,false); sapin(g,424,b-12,gPage==1?60:84,true); } cadeau(g,366,b-8,17,0xD9273A,0xFFD76A); cadeau(g,386,b-6,13,0x2F9E6E,0xFFFFFF); }
}
void neigeSur(Graphics& g, Rf r, int graine) {      // un peu de neige posée en haut des cartes
    if (gTheme!=2) return; GraphicsPath p; float x=r.X+7, f=r.GetRight()-7, y=r.Y; std::vector<PointF> v; v.push_back(PointF(f,y+1)); int n=std::max(4,(int)((f-x)/17)); float pas=(f-x)/n;
    for (int k=0;k<n;k++) { float a=f-k*pas, b=a-pas, h=2.5f+((graine*31+k*47)%10)*.55f; v.push_back(PointF(a-1,y+h+2)); v.push_back(PointF(b+1,y+h+2)); v.push_back(PointF(b,y+1.2f)); }
    p.AddBeziers(v.data(),(INT)v.size()); p.AddBezier(x,y+1.2f,x+2,y-4.5f,f-2,y-4.5f,f,y+1); p.CloseFigure(); SolidBrush b(hx(0xF7FBFF)); g.FillPath(&b,&p);
}
void traineau(Graphics& g) {
    float c=std::fmod(gT,17.f)/9.f; if (c>1||!gAnime) return; float x=-130+c*720, y=116-18*std::sin(c*(float)PI)+3*std::sin(gT*3); Color o=hx(0xFFE2A0); Pen n(o,1.6f); n.SetStartCap(LineCapRound); n.SetEndCap(LineCapRound); SolidBrush b(o);
    for (int k=0;k<10;k++) halo(g,x-8-k*9,y+6+4*std::sin(k*1.7f+gT*4),5-k*.35f,hx(0xFFE9A8),.7f-k*.065f);
    PointF t[7]={{x,y-5},{x+2,y+6},{x+6,y+8},{x+14,y+8},{x+24,y+8},{x+27,y+4},{x+27,y-3}}; GraphicsPath q; q.AddBeziers(t,7); q.AddLine(PointF(x+27,y-3),PointF(x+18,y+1)); q.AddLine(PointF(x+18,y+1),PointF(x+8,y)); q.CloseFigure(); g.FillPath(&b,&q);
    g.DrawBezier(&n,x-2,y+12,x+10,y+13,x+24,y+13,x+31,y+7); g.DrawLine(&n,x+7,y+8,x+7,y+12); g.DrawLine(&n,x+20,y+8,x+20,y+12); rond(g,o,x+13,y-4,5,6); rond(g,o,x+14,y-12,3.4f,3.4f); PointF h[3]={{x+10,y-13},{x+18,y-13},{x+9,y-20}}; g.FillPolygon(&b,h,3); rond(g,o,x+3,y-5,4.5f,6);
    for (int k=0;k<3;k++) { float rx=x+44+k*20, ry=y+2*std::sin(gT*9+k*2), a=3*std::sin(gT*14+k); g.DrawLine(&n,x+27,y+1,rx,ry); rond(g,o,rx+4,ry,6.5f,3); g.DrawLine(&n,rx+9,ry-1,rx+12,ry-6); rond(g,o,rx+13.5f,ry-7,2.8f,1.9f); g.DrawLine(&n,rx+12,ry-8,rx+10,ry-13); g.DrawLine(&n,rx+11,ry-11,rx+14,ry-13); g.DrawLine(&n,rx,ry+2,rx-2-a,ry+8); g.DrawLine(&n,rx+8,ry+2,rx+10+a,ry+8); if (k==2) { halo(g,rx+16.5f,ry-6.5f,5,hx(0xFF3040),.9f); rond(g,hx(0xFF4050),rx+16.5f,ry-6.5f,1.5f,1.5f); } }
}
void pereNoel(Graphics& g, float cx, float cy, float on, float niv, float survol) {
    auto X=[&](float v){ return cx+v*1.06f*(1+.03f*survol); }; auto Y=[&](float v){ return cy+4+v*1.06f*(1+.03f*survol); }; const float k=1.06f*(1+.03f*survol);
    auto e=[&](Color c, float x, float y, float rx, float ry){ rond(g,c,X(x),Y(y),rx*k,ry*k); }; Color blanc=hx(0xFFFFFF), ombreB=hx(0xD3DEEA), peau=hx(0xF8CDAB);
    const float barbe[9][3]={{-33,8,13},{33,8,13},{-34,24,15},{34,24,15},{-24,40,16},{24,40,16},{-9,50,15},{9,50,15},{0,38,22}};
    for (auto& b:barbe) e(ombreB,b[0],b[1]+2.5f,b[2],b[2]); for (auto& b:barbe) e(blanc,b[0],b[1],b[2],b[2]);
    e(peau,0,3,29,27); e(hx(0xF08A78,150),-18,12,6.5f,5); e(hx(0xF08A78,150),18,12,6.5f,5);
    Pen t(hx(0x2A1C18),2.6f*k); t.SetStartCap(LineCapRound); t.SetEndCap(LineCapRound); bool cligne=std::fmod(gT,4.6f)<.13f;
    if (on<.5f) { g.DrawArc(&t,X(-16),Y(-6),10*k,8*k,15,150); g.DrawArc(&t,X(6),Y(-6),10*k,8*k,15,150); }      // il dort
    else if (cligne) { g.DrawLine(&t,X(-15),Y(0),X(-7),Y(0)); g.DrawLine(&t,X(7),Y(0),X(15),Y(0)); }
    else for (float q:{-11.f,11.f}) { e(hx(0x2A1C18),q,-1,3.9f,4.9f); e(blanc,q+1.3f,-2.8f,1.4f,1.6f); }
    Pen s(blanc,4.4f*k); s.SetStartCap(LineCapRound); s.SetEndCap(LineCapRound); float h=on*(2+3*niv); g.DrawArc(&s,X(-19),Y(-13-h),15*k,9*k,200,140); g.DrawArc(&s,X(4),Y(-13-h),15*k,9*k,200,140);
    float ouv=on>.5f?3.f+std::min(1.f,niv*1.5f)*10:2.2f; e(hx(0x7E1420),0,26+ouv*.35f,7.5f,ouv); if (ouv>6) e(hx(0xF07A80),0,28+ouv*.65f,4.6f,ouv*.35f);
    for (int c=-1;c<=1;c+=2) { PointF m[7]={{X(0),Y(15)},{X(c*7.f),Y(12)},{X(c*20.f),Y(12)},{X(c*28.f),Y(20)},{X(c*20.f),Y(26)},{X(c*7.f),Y(26)},{X(0),Y(19)}}; GraphicsPath p; p.AddBeziers(m,7); p.CloseFigure(); SolidBrush b(hx(0xF1F5FA)); g.FillPath(&b,&p); Pen o(hx(0xC4D1DF),1); g.DrawPath(&o,&p); }
    e(hx(0xE9967A),0,11,6.6f,5.6f); e(hx(0xFFD9C4),-2,9,2,1.5f);
    float b=on*(3*std::sin(gT*3)+5*niv); PointF c[10]={{X(-33),Y(-14)},{X(-33),Y(-44)},{X(-14),Y(-62)},{X(10),Y(-59)},{X(34),Y(-56)},{X(48),Y(-40)},{X(52),Y(-20+b)},{X(43),Y(-31+b*.5f)},{X(34),Y(-30)},{X(33),Y(-14)}};
    GraphicsPath p; p.AddBeziers(c,10); p.CloseFigure(); Color r1=mel(hx(0xB5303D),hx(0xF0344A),on), r2=mel(hx(0x7C1622),hx(0xB51526),on); LinearGradientBrush br(PointF(0,Y(-63)),PointF(0,Y(-12)),r1,r2); g.FillPath(&br,&p);
    Pen pli(hx(0x5E0A14,90),1.8f*k); pli.SetStartCap(LineCapRound); pli.SetEndCap(LineCapRound); g.DrawBezier(&pli,X(20),Y(-20),X(24),Y(-34),X(30),Y(-40),X(40),Y(-40)); g.DrawBezier(&pli,X(-14),Y(-22),X(-12),Y(-38),X(-4),Y(-46),X(6),Y(-48));
    for (int i=0;i<9;i++) e(ombreB,-34+i*8.5f,-13.5f+(i%2),7.5f,7.5f); for (int i=0;i<9;i++) e(blanc,-34+i*8.5f,-16+(i%2)-std::cos((i-4)*.4f)*2,7.5f,7.5f);
    e(ombreB,53,-13+b,9.5f,9.5f); e(blanc,52,-15+b,9,9);
    if (on<.5f) for (int i=0;i<3;i++) { float a=gAnime?std::fmod(gT*.35f+i*.33f,1.f):.3f+i*.25f; ecrire(g,L"z",Rf(X(50+a*16+3*std::sin(a*9)),Y(-38-a*34),20,20),10+a*8,alpha(hx(0xFFFFFF),(1-a)*1.2f*(1-on)),true); }
}
void peindreFond() {
    int W=S(LARG), H=S(HAUT); gCible=gFondPix; Color h=T().haut, b=T().bas;
    for (int j=0;j<H;j++) for (int i=0;i<W;i++) { int t=trame(i,j), k=j*256/H; auto f=[&](int x,int y){ return (x*256+(y-x)*k+t)>>8; }; gFondPix[j*W+i]=0xFF000000|f(h.GetR(),b.GetR())<<16|f(h.GetG(),b.GetG())<<8|f(h.GetB(),b.GetB()); }
    Bitmap bm(W,H,W*4,PixelFormat32bppPARGB,(BYTE*)gFondPix); Graphics g(&bm); g.ScaleTransform(gDpi/96.f,gDpi/96.f); g.SetSmoothingMode(SmoothingModeAntiAlias);
    if (gTheme!=2) { halo(g,30,60,360,T().amb1,gTheme==1?.42f:.30f); halo(g,450,(float)HAUT-90,380,T().amb2,gTheme==1?.40f:.20f); if (gTheme==0) for (int k=0;k<46;k++) { float a=(k*37%100)/100.f; halo(g,(float)(k*97%LARG),(float)((k*151+40)%HAUT),1.6f+a*1.6f,hx(0xFFFFFF),.10f+.30f*a); } }
    if (gTheme==2) decorNoel(g);
    gFondTheme=gTheme*3+gPage;
}
void guirlande(Graphics& g) {
    const unsigned C[4]={0xFF4D5E,0xFFC857,0x6FD3FF,0xFFF3D6}; Pen f(hx(0x06170F),1.6f); int n=0;
    for (int s=0;s<4;s++) {
        float x0=-10+s*120.f, x1=x0+120; auto yy=[&](float t){ return 50+4*18*t*(1-t); };
        PointF p[13]; for (int i=0;i<13;i++) p[i]=PointF(x0+(x1-x0)*i/12.f,yy(i/12.f)); g.DrawCurve(&f,p,13);
        for (int i=0;i<4;i++,n++) {
            float t=(i+.5f)/4, x=x0+120*t, y=yy(t)+6; Color c=hx(C[n%4]);
            float a=gAnime?.62f+.38f*std::sin(gT*1.9f+n*2.1f):.9f;
            halo(g,x,y,19,c,.55f*a); SolidBrush b(mel(hx(0x2B4A3E),c,.35f+.65f*a)), k(hx(0x06170F));
            g.FillRectangle(&k,x-2,y-7,4.f,4.f); g.FillEllipse(&b,x-4,y-4,8.f,11.f);
        }
    }
}
void boutonMarche(Graphics& g) {
    const float x=230,y=156; float h=gChaud[Z_START], on=gLueur, niv=gNiv;
    halo(g,x,y,112+34*niv,T().lueur,.12f*h+on*(.42f+.4f*niv));
    for (int i=0;i<60;i++) {      // couronne de lumière, poussée par le niveau réel de la voix
        float a=i*6*(float)PI/180, o=.5f+.5f*std::sin(i*1.7f+gT*7)*std::cos(i*.63f-gT*4.3f), l=2+on*niv*17*(.25f+.75f*o);
        Pen p(mel(T().bord,T().lueur,on*(.45f+.55f*std::min(1.f,niv*1.6f))),2.6f); p.SetStartCap(LineCapRound); p.SetEndCap(LineCapRound);
        g.DrawLine(&p,x+std::cos(a)*70,y+std::sin(a)*70,x+std::cos(a)*(70+l),y+std::sin(a)*(70+l));
    }
    if (gTheme==2) { pereNoel(g,x,y,on,niv,h); return; }
    float r=58; Color c1=mel(mel(T().carte,T().survol,h),T().accent,on), c2=mel(T().carte,T().accent2,on);
    LinearGradientBrush b(PointF(0,y-r-1),PointF(0,y+r+1),mel(c1,hx(0xFFFFFF),gTheme==1&&on<.5f?0:.12f),c2); g.FillEllipse(&b,x-r,y-r,2*r,2*r);
    Pen p(mel(T().accent,T().lueur,on),2); g.DrawEllipse(&p,x-r,y-r,2*r,2*r);
    Color ic=mel(gTheme==1?T().accent:T().texte,T().surAccent,on); Pen k(ic,5); k.SetStartCap(LineCapRound); k.SetEndCap(LineCapRound);
    g.DrawArc(&k,x-19,y-17,38.f,38.f,-52,284); g.DrawLine(&k,x,y-24,x,y-3);
}
void animer(Graphics& g) {
    if (gTheme==2) {
        if (gPage==0) traineau(g); SolidBrush b(hx(0xFFFFFF,170)); for (auto& f:gNeige) g.FillEllipse(&b,f.x+6*std::sin(f.p+f.y*.02f),f.y,f.r*2,f.r*2);
        guirlande(g);
    }
    if (gPage==0) boutonMarche(g);
}
void dessiner(Graphics& g) {
    auto& t=T(); placer();
    { const float a[5]={-9.5f,-6,-2,-6,-9.5f}, h[5]={19,8,8.5f,8,19}; for (int k=0;k<5;k++) { GraphicsPath p; arrondi(p,Rf(22+k*5.4f,24+a[k],3.4f,h[k]),3.4f); SolidBrush b(gTheme==2?t.lueur:t.texte); g.FillPath(&b,&p); } }      // le M du logo
    int ch=choisie(); ecrire(g,gPage==2?L"On ne t'entend pas ?":gPage&&ch>=0?gVoix[ch].nom:L"My Voice",Rf(54,8,gMajPrete?145:280,32),17,t.texte,true);
    auto rond=[&](int id){ Rf r=zone(id); if (!r.Width) r=Rf(id==Z_FERMER?418:id==Z_REDUIRE?384:340,9,30,30); boite(g,r,16,alpha(id==Z_FERMER?hx(0xD62B3F):t.survol,gChaud[id]),Color(0,0,0,0)); return PointF(r.X+15,r.Y+15); };
    auto plat=[&](int id,const wchar_t* s,bool vif){ Rf r=zone(id); if (!r.Width) return; boite(g,r,16,vif?mel(t.accent,hx(0xFFFFFF),gChaud[id]*.15f):mel(t.carte,t.survol,gChaud[id]),vif?Color(0,0,0,0):t.bord); ecrire(g,s,r,13,vif?t.surAccent:t.texte,vif,1); };
    plat(Z_MAJ,L"Mettre à jour",true);
    PointF c=rond(Z_FERMER); Color cf=mel(t.texte,hx(0xFFFFFF),gChaud[Z_FERMER]); trait(g,cf,1.7f,{{c.X-5,c.Y-5},{c.X+5,c.Y+5}}); trait(g,cf,1.7f,{{c.X+5,c.Y-5},{c.X-5,c.Y+5}});
    c=rond(Z_REDUIRE); trait(g,t.texte,1.7f,{{c.X-5,c.Y+1},{c.X+5,c.Y+1}});
    c=rond(Z_REGLAGES);
    if (gPage) trait(g,t.texte,1.9f,{{c.X+2,c.Y-6},{c.X-4,c.Y},{c.X+2,c.Y+6}});
    else for (int i=0;i<3;i++) { float y=c.Y-6+i*6, k=c.X+(i==1?-3:3); trait(g,t.texte,1.7f,{{c.X-8,y},{c.X+8,y}}); SolidBrush b(t.texte); g.FillEllipse(&b,k-2.8f,y-2.8f,5.6f,5.6f); }
    if (gPage==0) {
        ecrire(g,!gMarche?L"Prêt à parler":gSilence?L"Je n'entends pas ton micro":gCalib>=0?L"Je me règle sur ta voix":gReglages.actif?L"Ta voix est transformée":L"Ta vraie voix, sans effet",Rf(24,243,412,26),18,t.texte,true,1);
        ecrire(g,gMarche&&!gSilence&&gCalib>=0?L"Parle normalement, je m'adapte à ton micro : "+std::to_wstring(gCalib)+L" %":gMarche&&gSilence?L"Il est coupé ou débranché : regarde le bouton du casque et NGENUITY."+wstring():gEtat,Rf(40,270,380,38),13,t.doux,false,1,0,true);
        champ(g,Z_MICRO,L"");
        auto carte=[&](int i, bool tenue) {
            auto p=gPlace.find(gVoix[i].id); Rf r=fente(i); if (p!=gPlace.end()) { r.X=p->second.X; r.Y=p->second.Y; }
            bool a=voixActive(i); float h=gGlisse?0:gChaud[Z_VOIX+i];
            if (tenue) {      // soulevée : un peu plus grande, avec son ombre
                r.Inflate(3*gLeve,2*gLeve); for (int k=6;k>0;k--) { Rf o=r; o.Offset(0,7*gLeve); o.Inflate(k*2.f,k*2.f); boite(g,o,20+k*4.f,hx(0,(int)(15*gLeve)),Color(0,0,0,0)); }
            }
            if (a) for (int k=4;k>0;k--) { Rf o=r; o.Inflate(k*2.f,k*2.f); boite(g,o,20+k*4.f,alpha(gTheme==2?t.accent:t.lueur,gTheme==0?.09f:.07f),Color(0,0,0,0)); }
            if (a) { plein(g,r,20); if (tenue) boite(g,r,20,Color(0,0,0,0),t.lueur); } else { ombre(g,r,20); boite(g,r,20,mel(t.carte,t.survol,tenue?1:h),tenue?t.lueur:mel(t.bord,t.accent,h*.8f)); }
            neigeSur(g,r,(int)gVoix[i].nom.size()*7+gVoix[i].icone); Color k=a?t.surAccent:t.texte; icone(g,gVoix[i].icone,r.X+r.Width/2,r.Y+23,k); ecrire(g,gVoix[i].nom,Rf(r.X+4,r.Y+38,r.Width-8,20),13,k,a,1);
            float v=tenue?1:h; if (v>.05f) { SolidBrush b(alpha(a?t.surAccent:t.doux,v*.8f)); for (int n=0;n<6;n++) g.FillEllipse(&b,r.GetRight()-16+(n%2)*5,r.Y+9+(n/2)*5,2.6f,2.6f); }     // poignée
        };
        if (gGlisse) { Rf f=fente(gPris); GraphicsPath p; arrondi(p,f,20); Pen n(alpha(t.lueur,.55f),1.5f); REAL dash[2]={3,3}; n.SetDashPattern(dash,2); g.DrawPath(&n,&p); }
        for (int i=0;i<(int)gVoix.size();i++) if (!(gGlisse&&i==gPris)) carte(i,false);
        {   // voix brute, sans aucun effet
            Rf r(24,524+gBas,412,42); bool a=!gReglages.actif; float h=gChaud[Z_NORMAL];
            if (a) for (int k=4;k>0;k--) { Rf o=r; o.Inflate(k*2.f,k*2.f); boite(g,o,20+k*4.f,alpha(gTheme==2?t.accent:t.lueur,gTheme==0?.09f:.07f),Color(0,0,0,0)); }
            if (a) plein(g,r,20); else { ombre(g,r,20); boite(g,r,20,mel(t.carte,t.survol,h),mel(t.bord,t.accent,h*.8f)); }
            neigeSur(g,r,11); ecrire(g,L"Sans config (ma vraie voix)",r,14,a?t.surAccent:t.texte,a,1);
        }
        interrupteur(g,Z_ECOUTE,L"M'entendre dans mon casque",gEcoutes);
        { Rf r(24,624+gBas,412,40); ombre(g,r,18); boite(g,r,18,mel(t.carte,t.survol,gChaud[Z_AIDE]),mel(t.bord,t.accent,gChaud[Z_AIDE]*.8f)); ecrire(g,L"On ne t'entend pas ?",r,14,t.texte,true,1); }
        ombre(g,Rf(24,676+gBas,412,42),20); boite(g,Rf(24,676+gBas,412,42),20,t.carte,t.bord);
        for (int i=0;i<3;i++) { Rf r(28+(i+1)%3*136,680+gBas,132,34); bool a=i==gTheme;
            if (a) plein(g,r,16); else boite(g,r,16,alpha(t.survol,gChaud[Z_THEME+i]),Color(0,0,0,0)); ecrire(g,THEMES[i].nom,r,13.5f,a?t.surAccent:t.texte,a,1); }
        if (gGlisse) carte(gPris,true);
    } else if (gPage==2) {
        int v=choisie(); wstring nom=gReglages.actif&&v>=0?L"« "+gVoix[v].nom+L" »":L"ta vraie voix"; float y=112;
        auto section=[&](const wchar_t* s){ ecrire(g,s,Rf(26,y,408,24),15.5f,t.texte,true); y+=32; };
        auto controle=[&](bool ok, const wstring& oui, const wstring& non){
            SolidBrush b(ok?hx(gTheme==1?0x1E8E4E:0x4CC97F):hx(gTheme==1?0xC62828:0xFF6B6B)); g.FillEllipse(&b,26.f,y+1,20.f,20.f); Color c=gTheme==1?hx(0xFFFFFF):hx(0x10201A);
            if (ok) trait(g,c,2.2f,{{31,y+11},{35,y+15},{42,y+7}}); else { trait(g,c,2.2f,{{32,y+7},{40,y+15}}); trait(g,c,2.2f,{{40,y+7},{32,y+15}}); }
            ecrire(g,ok?oui:non,Rf(56,y+1,378,36),14,t.texte,false,0,0,true); y+=ok?29:43; };
        section(L"Dans My Voice");
        controle(gMarche,L"My Voice est allumé",L"My Voice est éteint : appuie sur le gros bouton.");
        if (gMarche) controle(!gSilence,L"Ton micro est capté",L"Ton micro ne donne aucun son : regarde le bouton du casque et NGENUITY.");
        controle(estCable(nomChoix(1)),L"La voix part vers le câble",L"La voix ne part pas vers le câble : choisis « CABLE Input » dans les réglages.");
        y+=12; section(L"Dans Discord : Paramètres > Voix et vidéo");
        auto ligne=[&](const wchar_t* a, const wstring& b, bool fort){ Rf q(24,y,412,64); boite(g,q,18,t.carte,fort?t.accent:t.bord); ecrire(g,a,Rf(38,y+9,384,20),14,t.texte,true); ecrire(g,b,Rf(38,y+28,384,34),12.5f,t.doux,false,0,0,true); y+=71; };
        bool vm=contient(nomChoix(1),L"voicemeeter");
        ligne(vm?L"Micro : VoiceMeeter Output":L"Micro : CABLE Output",L"Pas ton casque directement, sinon l'effet ne passe pas.",false);
        bool effet=gReglages.actif;
        ligne(effet?L"Profil d'entrée audio : Studio":L"Profil d'entrée audio : au choix",effet?L"Pour "+nom+L", c'est obligatoire : « Isolement de la voix » prend l'effet pour du bruit et le coupe.":wstring(L"Avec ta vraie voix, « Isolement de la voix » marche aussi."),effet);
        ligne(L"Appuyer pour parler : désactivé",L"Si tu le laisses activé, tiens la touche pendant que tu parles.",false);
        ligne(L"Haut-parleur : ton casque",L"Jamais CABLE Input, sinon les autres s'entendent en écho.",false);
        ligne(L"Micro et casque : pas en sourdine",L"Les deux icônes en bas à gauche de Discord ne doivent pas être rouges.",false);
    } else {
        champ(g,Z_SORTIE,L"Envoyer la voix vers"); champ(g,Z_CASQUE,L"Mon casque");
        for (int i=0;i<5;i++) {
            auto& u=CUR[i]; Rf r(24,244+i*61,412,50); double v=gReglages.*u.val; wchar_t s[64];
            bool signe=u.val==&Reglages::hauteur||u.val==&Reglages::basses||u.val==&Reglages::volume;
            if (u.val==&Reglages::bruit&&v<=-60) wcscpy(s,L"désactivé"); else swprintf(s,64,signe&&v>0?L"+%g %ls":L"%g %ls",v,u.unite);
            ecrire(g,u.nom,Rf(r.X+2,r.Y,250,22),14.5f,t.texte); ecrire(g,s,Rf(r.X+210,r.Y,200,22),14.5f,t.doux,false,2);
            float x0=r.X+10, l=r.Width-20, y=r.Y+36, x=x0+l*(float)((v-u.mini)/(u.maxi-u.mini)), z=u.mini<0&&u.maxi>0?x0+l/2:x0;
            Pen f(t.bord,6), a(t.accent,6); for (Pen* p:{&f,&a}) { p->SetStartCap(LineCapRound); p->SetEndCap(LineCapRound); }
            g.DrawLine(&f,x0,y,x0+l,y); if (std::fabs(x-z)>1) g.DrawLine(&a,z,y,x,y);
            float h=gTire==i?1:gChaud[Z_CUR+i]; halo(g,x,y,22,t.lueur,.5f*h); SolidBrush b(gTheme==1?t.accent:hx(0xFFFFFF)); g.FillEllipse(&b,x-8,y-8,16.f,16.f);
        }
        interrupteur(g,Z_ACTIF,L"Effet activé (coupe pour ta vraie voix)",gReglages.actif);
        bool m=modifiee(); plat(Z_GARDER,m?L"Enregistrer":L"Enregistré",m); plat(Z_DEFAUT,L"Remettre par défaut",false); plat(Z_NOUVELLE,L"Créer une nouvelle voix",false); plat(Z_EFFACER,L"Supprimer cette voix",false); plat(Z_RECAL,L"Refaire le calibrage",false); interrupteur(g,Z_AUTO,L"Lancer au démarrage du PC",gAuto);
    }
    if (gListe) {
        Rf c=champListe(gListe); int k=gListe-Z_MICRO, n=(int)table(k).size(), v=std::min(n,VUS); Rf r(c.X,c.Y+c.Height+6,c.Width,v*38+10.f);
        for (int i=5;i>0;i--) { Rf o=r; o.Offset(0,3); o.Inflate(i*2.f,i*2.f); boite(g,o,16+i*4.f,hx(0,14),Color(0,0,0,0)); }
        boite(g,r,18,mel(t.carte,gTheme==1?hx(0xFFFFFF):t.bas,.15f),t.accent);
        for (int i=gDefile;i<gDefile+v;i++) { Rf q=zone(Z_ITEM+i); bool a=i==gChoix[k]; boite(g,q,12,alpha(t.survol,gSurvol==Z_ITEM+i?1.f:0.f),Color(0,0,0,0)); ecrire(g,table(k)[i].nom,Rf(q.X+12,q.Y,q.Width-44,q.Height),14,t.texte,a); if (a) { float x=q.GetRight()-20,y=q.Y+19; trait(g,gTheme==2?t.lueur:t.accent,2.2f,{{x-5,y},{x-1,y+4},{x+6,y-4}}); } }
        if (n>v) { SolidBrush b(alpha(t.doux,.6f)); float H=v*38.f; g.FillRectangle(&b,r.GetRight()-5,r.Y+5+H*gDefile/n,2.f,H*v/n); }
    }
    if (gClavier&&gFocus) { Rf r=zone(gFocus); if (r.Width) { r.Inflate(3,3); GraphicsPath p; arrondi(p,r,gFocus==Z_START?122:22); Pen n(t.texte,2); g.DrawPath(&n,&p); } }
}
void rendre() {
    if (gFondTheme!=gTheme*3+gPage) peindreFond();
    const int W=S(LARG), H=S(HAUT); GdiFlush();
    auto sur=[&](DWORD* pix, void (*f)(Graphics&)) {
        gCible=pix; Bitmap bm(W,H,W*4,PixelFormat32bppPARGB,(BYTE*)pix); Graphics g(&bm); g.ScaleTransform(gDpi/96.f,gDpi/96.f);
        g.SetSmoothingMode(SmoothingModeAntiAlias); g.SetPixelOffsetMode(PixelOffsetModeHalf); g.SetTextRenderingHint(TextRenderingHintAntiAlias); f(g);
    };
    if (gFigeSale) { memset(gCouche,0,W*H*4); sur(gCouche,dessiner); gFigeSale=false; }
    memcpy(gPix,gFondPix,W*H*4); sur(gPix,animer);
    for (int i=0;i<W*H;i++) {
        DWORD c=gCouche[i], a=c>>24; if (!a) continue; if (a==255) { gPix[i]=c; continue; }
        DWORD p=gPix[i], n=256-a, rb=((p&0xFF00FF)*n>>8)&0xFF00FF, v=((p&0xFF00)*n>>8)&0xFF00; gPix[i]=0xFF000000|((c&0xFFFFFF)+(rb|v));
    }
    InvalidateRect(gWnd,0,0);
}

void dimensionner() {      // la fenêtre grandit avec le nombre de voix
    int rang=std::max(2,((int)gVoix.size()+2)/3); gBas=(rang-2)*72; HAUT=738+gBas; gSale=true;
    HDC dc=GetDC(0); int ecran=GetDeviceCaps(dc,LOGPIXELSX); RECT z; SystemParametersInfoW(SPI_GETWORKAREA,0,&z,0);
    gDpi=std::min<int>(ecran,std::max<int>(72,(z.bottom-z.top)*96/HAUT));    // tient toujours à l'écran
    int W=S(LARG), H=S(HAUT); static HBITMAP bm=0; static int w0=0,h0=0;
    if (W!=w0||H!=h0) {
        BITMAPINFO bi={}; bi.bmiHeader={sizeof(BITMAPINFOHEADER),W,-H,1,32,BI_RGB}; if (!gMem) gMem=CreateCompatibleDC(dc);
        HBITMAP n=CreateDIBSection(dc,&bi,DIB_RGB_COLORS,(void**)&gPix,0,0); SelectObject(gMem,n); if (bm) DeleteObject(bm); bm=n; w0=W; h0=H;
        delete[] gFondPix; delete[] gCouche; gFondPix=new DWORD[W*H]; gCouche=new DWORD[W*H]; gFondTheme=-1; gFigeSale=true;
        if (gWnd) { RECT p; GetWindowRect(gWnd,&p); int y=std::max<int>(z.top,std::min<int>(p.top,z.bottom-H)); SetWindowPos(gWnd,0,p.left,y,W,H,SWP_NOZORDER|SWP_NOACTIVATE); rendre(); }
    }
    ReleaseDC(0,dc);
}

// ---- gestes
void fermerListe() { gListe=0; gSurvol=0; }
void ouvrirListe(int id) {
    if (!gMarche) appareils(nomChoix(0),nomChoix(1),nomChoix(2));     // voit ce qui vient d'être branché
    if (table(id-Z_MICRO).empty()) return;
    gListe=id; gDefile=0; int i=gChoix[id-Z_MICRO]; if (i>=VUS) gDefile=i-VUS+1; gSurvol=Z_ITEM+std::max(0,i);
}
void prendre(int id) {
    if (id>=Z_ITEM) { int k=gListe-Z_MICRO; bool autre=gChoix[k]!=id-Z_ITEM; gChoix[k]=id-Z_ITEM; fermerListe(); majEtat(); if (autre&&gMarche) demarrer(); return; }
    if (id>=Z_VOIX&&id<Z_VOIX+(int)gVoix.size()) { mettreVoix(id-Z_VOIX); return; }
    if (id>=Z_THEME&&id<Z_THEME+3) { gTheme=id-Z_THEME; ecrireIni(L"theme",std::to_wstring(gTheme)); return; }
    switch (id) {
    case Z_FERMER: PostMessageW(gWnd,WM_CLOSE,0,0); break;
    case Z_REDUIRE: ShowWindow(gWnd,SW_MINIMIZE); break;
    case Z_REGLAGES: if (gPage) oublierEssai(); gPage=!gPage; break;
    case Z_START: gAttente=0; if (gMarche) arreter(); else demarrer(); break;
    case Z_MICRO: case Z_SORTIE: case Z_CASQUE: ouvrirListe(id); break;
    case Z_ECOUTE: gEcoutes=!gEcoutes; if (gMarche) demarrer(); break;
    case Z_MAJ: appliquerMaj(); break;
    case Z_AIDE: gPage=2; break;
    case Z_RECAL: gAppriseOk=false; ecrireIni(L"clean_micro",L""); { bool m=gMarche; arreterAudio(); delete gEnCours; gEnCours=nullptr; if (m) demarrer(); } gPage=0; break;
    case Z_GARDER: enregistrer(); break;
    case Z_DEFAUT: parDefautVoix(); break;
    case Z_NOUVELLE: garderVoix(); break;
    case Z_AUTO: mettreAuto(!gAuto); break;
    case Z_EFFACER: { int i=persoActive(); if (i>=0) { gMods.erase(gId); garderMod(gId); gVoix.erase(gVoix.begin()+i); garderPersos(); mettreVoix(0); dimensionner(); } break; }
    case Z_NORMAL: gVerrou.prendre(); gReglages.actif=false; gVerrou.rendre(); break;
    case Z_ACTIF: gVerrou.prendre(); gReglages.actif=!gReglages.actif; gVerrou.rendre(); break;
    }
}
void tirer(float x) { auto& c=CUR[gTire]; regler(gTire,c.mini+(c.maxi-c.mini)*(x-34)/392); }
bool touche(WPARAM k) {
    if (gPris>=0) { if (k==VK_ESCAPE) lacher(true); return true; }
    gClavier=true;
    if (GetKeyState(VK_CONTROL)<0&&gPage==0&&!gListe&&gFocus>=Z_VOIX&&gFocus<Z_VOIX+(int)gVoix.size()) {      // Ctrl + flèches : déplacer au clavier
        int i=gFocus-Z_VOIX, j=i+(k==VK_LEFT?-1:k==VK_RIGHT?1:k==VK_UP?-3:k==VK_DOWN?3:0);
        if (j!=i&&j>=0&&j<(int)gVoix.size()) { Voix v=gVoix[i]; gVoix.erase(gVoix.begin()+i); gVoix.insert(gVoix.begin()+j,v); gFocus=Z_VOIX+j; garderOrdre(); return true; }
    }
    if (gListe) {
        int n=(int)table(gListe-Z_MICRO).size(), i=gSurvol>=Z_ITEM?gSurvol-Z_ITEM:0;
        if (k==VK_ESCAPE||k==VK_TAB) fermerListe(); else if (k==VK_RETURN||k==VK_SPACE) prendre(Z_ITEM+i);
        else if (k==VK_DOWN||k==VK_UP) { i=std::min(n-1,std::max(0,i+(k==VK_DOWN?1:-1))); gSurvol=Z_ITEM+i; gDefile=std::min(std::max(gDefile,i-VUS+1),i); }
        return true;
    }
    if (k==VK_ESCAPE&&gPage) { oublierEssai(); gPage=0; return true; }
    if (k==VK_TAB) {
        placer(); int n=(int)gZones.size(), i=-1; for (int j=0;j<n;j++) if (gZones[j].id==gFocus) i=j;
        bool av=GetKeyState(VK_SHIFT)>=0; if (i<0) i=av?2:0; i=(i+(av?1:n-1))%n; gFocus=gZones[i].id; return true;
    }
    if (k==VK_RETURN||k==VK_SPACE) { if (gFocus&&(gFocus<Z_CUR||gFocus==Z_RECAL||gFocus==Z_AUTO)) prendre(gFocus); return true; }
    if ((k==VK_LEFT||k==VK_RIGHT)&&gFocus>=Z_CUR&&gFocus<Z_CUR+5) { int i=gFocus-Z_CUR; regler(i,gReglages.*CUR[i].val+(k==VK_RIGHT?1:-1)*CUR[i].pas); return true; }
    return false;
}
bool avancer() {
    static int repos=0; bool bouge=gMarche||(gTheme==2&&gAnime)||gLueur>.005f||gNiv>.005f;
    DWORD m=GetTickCount(); float d=std::min(.1f,(m-gAvant)/1000.f); gAvant=m; if (gAnime) gT+=d;
    for (int i=1;i<Z_MAX;i++) { float c=i==gSurvol?1:0; if (std::fabs(c-gChaud[i])>.01f) bouge=gFigeSale=true; else if (gChaud[i]!=c) { gChaud[i]=c; bouge=gFigeSale=true; } gChaud[i]+=(c-gChaud[i])*std::min(1.f,d*14); }
    gLueur+=((gMarche?1:0)-gLueur)*std::min(1.f,d*8);
    float n=gMoteur?std::min(1.f,gMoteur->niveau*2.6f):0; gNiv+=(n-gNiv)*std::min(1.f,d*(n>gNiv?24:9));
    if (animerCartes(d)) bouge=gFigeSale=true;
    if (gTheme==2&&gAnime) for (auto& f:gNeige) { f.y+=f.v*d; if (f.y>HAUT) { f.y=-6; f.x=(float)(rand()%LARG); } }
    if (gSale) gFigeSale=true; repos=bouge||gSale?0:repos+1; gSale=false; return repos<3;
}
// ---- icône en bas à droite : la croix range la fenêtre, la voix continue
NOTIFYICONDATAW gIcone={}; UINT gBarre=0; wstring gBulle;
wstring bulle() { int i=choisie(); return !gMarche?L"My Voice : éteint":gSilence?L"My Voice : je n'entends pas ton micro":L"My Voice : "+(gReglages.actif&&i>=0?gVoix[i].nom:wstring(L"ma vraie voix")); }
void poserIcone() {
    gIcone.cbSize=sizeof gIcone; gIcone.hWnd=gWnd; gIcone.uID=1; gIcone.uFlags=NIF_ICON|NIF_MESSAGE|NIF_TIP|NIF_SHOWTIP; gIcone.uCallbackMessage=WM_ICONE;
    gIcone.hIcon=(HICON)LoadImageW(GetModuleHandleW(0),MAKEINTRESOURCEW(1),IMAGE_ICON,GetSystemMetrics(SM_CXSMICON),GetSystemMetrics(SM_CYSMICON),0);
    gBulle=bulle(); lstrcpynW(gIcone.szTip,gBulle.c_str(),128); Shell_NotifyIconW(NIM_ADD,&gIcone);
}
void retirerIcone() { Shell_NotifyIconW(NIM_DELETE,&gIcone); }
void suivreIcone() { wstring b=bulle(); if (b==gBulle) return; gBulle=b; gIcone.uFlags=NIF_TIP|NIF_SHOWTIP; lstrcpynW(gIcone.szTip,b.c_str(),128); Shell_NotifyIconW(NIM_MODIFY,&gIcone); }
void quitter() { oublierEssai(); sauver(); arreterAudio(); if (gMutex) CloseHandle(gMutex); gMutex=0; ShowWindow(gWnd,SW_HIDE); retirerIcone(); ExitProcess(0); }      // l'icône en dernier : la retirer peut prendre un moment
void rangerFenetre() {
    oublierEssai(); gPage=0; fermerListe(); lacher(true); sauver(); ShowWindow(gWnd,SW_HIDE);
    if (lireIni(L"bulle")!=L"1") {      // expliqué une seule fois
        ecrireIni(L"bulle",L"1"); gIcone.uFlags=NIF_INFO; gIcone.dwInfoFlags=NIIF_USER; lstrcpynW(gIcone.szInfoTitle,L"My Voice tourne toujours",64); lstrcpynW(gIcone.szInfo,L"Il est ici, en bas à droite. Clic pour l'ouvrir, clic droit pour quitter.",256); Shell_NotifyIconW(NIM_MODIFY,&gIcone);
    }
}
void montrerFenetre() { gSale=true; ShowWindow(gWnd,SW_SHOW); if (IsIconic(gWnd)) ShowWindow(gWnd,SW_RESTORE); SetForegroundWindow(gWnd); }
void menuIcone() {
    HMENU m=CreatePopupMenu(), v=CreatePopupMenu(); AppendMenuW(m,MF_STRING,1,L"Ouvrir My Voice"); SetMenuDefaultItem(m,1,0); AppendMenuW(m,MF_STRING,2,gMarche?L"Éteindre ma voix":L"Allumer ma voix");
    for (int i=0;i<(int)gVoix.size();i++) AppendMenuW(v,MF_STRING|(voixActive(i)?MF_CHECKED:0),100+i,gVoix[i].nom.c_str());
    AppendMenuW(v,MF_SEPARATOR,0,0); AppendMenuW(v,MF_STRING|(gReglages.actif?0:MF_CHECKED),99,L"Sans config (ma vraie voix)"); AppendMenuW(m,MF_POPUP,(UINT_PTR)v,L"Changer de voix");
    if (gMajPrete) AppendMenuW(m,MF_STRING,3,L"Mettre à jour"); AppendMenuW(m,MF_SEPARATOR,0,0); AppendMenuW(m,MF_STRING,4,L"Quitter");
    POINT p; GetCursorPos(&p); SetForegroundWindow(gWnd); int c=TrackPopupMenu(m,TPM_RETURNCMD|TPM_RIGHTBUTTON|TPM_BOTTOMALIGN,p.x,p.y,0,gWnd,0); PostMessageW(gWnd,WM_NULL,0,0); DestroyMenu(m); gSale=true;
    if (c==1) montrerFenetre(); else if (c==2) prendre(Z_START); else if (c==3) appliquerMaj(); else if (c==4) quitter(); else if (c==99) prendre(Z_NORMAL); else if (c>=100&&c<100+(int)gVoix.size()) mettreVoix(c-100);
}
LRESULT CALLBACK proc(HWND w, UINT m, WPARAM a, LPARAM b) {
    float x=GET_X_LPARAM(b)*96.f/gDpi, y=GET_Y_LPARAM(b)*96.f/gDpi;
    if (m==WM_LBUTTONDOWN||m==WM_LBUTTONUP||m==WM_KEYDOWN||m==WM_MOUSEWHEEL||m==WM_MOUSEMOVE||m==WM_SIZE) gSale=true;
    if (gBarre&&m==gBarre) { poserIcone(); return 0; }      // l'explorateur a redémarré
    switch (m) {
    case WM_CLOSE: rangerFenetre(); return 0;
    case WM_QUITTER: quitter(); return 0;
    case WM_ENDSESSION: if (a) sauver(); return 0;
    case WM_ICONE: if (LOWORD(b)==WM_LBUTTONUP) montrerFenetre(); else if (LOWORD(b)==WM_RBUTTONUP) menuIcone(); return 0;
    case WM_NCHITTEST: { POINT p={GET_X_LPARAM(b),GET_Y_LPARAM(b)}; ScreenToClient(w,&p); if (!gListe&&p.y<S(48)&&!sous(p.x*96.f/gDpi,p.y*96.f/gDpi)) return HTCAPTION; return HTCLIENT; }
    case WM_MOUSEMOVE:
        if (!gSuivi) { TRACKMOUSEEVENT t={sizeof t,TME_LEAVE,w,0}; TrackMouseEvent(&t); gSuivi=true; }
        if (gPris>=0) glisser(x,y); else if (gTire>=0) tirer(x); else { int s=sous(x,y); if (s||!gListe) gSurvol=s; }
        return 0;
    case WM_MOUSELEAVE: gSuivi=false; if (!gListe) gSurvol=0; return 0;
    case WM_SETCURSOR: if (LOWORD(b)==HTCLIENT) { POINT p; GetCursorPos(&p); ScreenToClient(w,&p); SetCursor(LoadCursor(0,gGlisse?IDC_SIZEALL:sous(p.x*96.f/gDpi,p.y*96.f/gDpi)?IDC_HAND:IDC_ARROW)); return 1; } break;
    case WM_LBUTTONDOWN: {
        gClavier=false; int s=sous(x,y);
        if (gListe&&!s) { fermerListe(); return 0; }
        gFocus=s<Z_ITEM?s:gFocus;
        if (s>=Z_CUR&&s<Z_CUR+5) { gTire=s-Z_CUR; SetCapture(w); tirer(x); } else if (s>=Z_VOIX&&s<Z_VOIX+(int)gVoix.size()) { gPris=s-Z_VOIX; gPx=x; gPy=y; SetCapture(w); } else if (s) { prendre(s); placer(); }
        return 0; }
    case WM_LBUTTONUP: case WM_CAPTURECHANGED:
        if (gPris>=0) { int i=gPris; bool g=gGlisse; lacher(m==WM_CAPTURECHANGED); if (!g&&m==WM_LBUTTONUP) prendre(Z_VOIX+i); gSurvol=sous(x,y); return 0; }
        if (gTire>=0) { gTire=-1; if (m==WM_LBUTTONUP) ReleaseCapture(); } return 0;
    case WM_MOUSEWHEEL: if (gListe) { int n=(int)table(gListe-Z_MICRO).size(); gDefile=std::max(0,std::min(std::max(0,n-VUS),gDefile-GET_WHEEL_DELTA_WPARAM(a)/120)); placer(); } return 0;
    case WM_KEYDOWN: if (touche(a)) return 0; break;
    case WM_TIMER: {
        if (gAttente>0&&--gAttente==0) { if (gMarche) gAttente=0; else attendreMicro(); }
        if (gMarche) for (int k=0;k<gNbDev;k++) if (ma_device_get_state(&gDev[k])==ma_device_state_stopped) { arreter(); gSale=true; gEtat=L"Un appareil a été débranché. Rebranche-le, puis relance."; break; }
        { bool m=gMoteur&&gMoteur->muet>200; if (m!=gSilence) { gSilence=m; gSale=true; } int k=calibrage(); if (k!=gCalib) { if (k<0&&gCalib>=0&&gMoteur&&gMoteur->clean.appris>=Clean::UTILE) garderAppris(); gCalib=k; gSale=true; } }
        static int n=0; n++; if (n%15==0) suivreIcone();
        if (cachee()||(GetForegroundWindow()!=w&&n%8)) return 0;      // au repos derrière un jeu
        static int pause=0; if (pause>0) { pause--; return 0; }
        if (avancer()) {       // sur un PC lent, moins d'images plutôt que plus de charge
            LARGE_INTEGER t0,t1,f; QueryPerformanceFrequency(&f); QueryPerformanceCounter(&t0); rendre(); QueryPerformanceCounter(&t1);
            pause=std::min(3,(int)((t1.QuadPart-t0.QuadPart)*1000/f.QuadPart/8));
        }
        return 0; }
    case WM_VOIX: { auto* l=(std::vector<Voix>*)b; poserVoix(*l); delete l; return 0; }
    case WM_MAJ: {     // tout de suite si on vient d'ouvrir, sinon un bouton, et jamais deux fois la même toute seule
        gMajPrete=gSale=true; if ((!gMarche||(gAuDemarrage&&cachee()))&&GetTickCount64()-gDebut<20000&&_wtoi(lireIni(L"essai").c_str())!=(int)a) { ecrireIni(L"essai",std::to_wstring((int)a)); appliquerMaj(); }
        return 0; }
    case WM_ERASEBKGND: return 1;
    case WM_PAINT: { PAINTSTRUCT p; HDC h=BeginPaint(w,&p); BitBlt(h,0,0,S(LARG),S(HAUT),gMem,0,0,SRCCOPY); EndPaint(w,&p); return 0; }
    case WM_DESTROY: sauver(); retirerIcone(); arreterAudio(); if (gCtxOk) ma_context_uninit(&gCtx); PostQuitMessage(0); return 0;
    }
    return DefWindowProcW(w,m,a,b);
}
int WINAPI WinMain(HINSTANCE hi, HINSTANCE, LPSTR, int montrer) {
    if (wcsstr(GetCommandLineW(),L"/desinstaller")) { desinstaller(); return 0; }
    gMutex=CreateMutexW(0,0,L"MyVoice_unique");
    if (GetLastError()==ERROR_ALREADY_EXISTS) { HWND w=FindWindowW(L"MyVoice",0); if (w) { if (!IsWindowVisible(w)) ShowWindow(w,SW_SHOW); if (IsIconic(w)) ShowWindow(w,SW_RESTORE); SetForegroundWindow(w); } return 0; }
    wstring moi=monChemin(), la=cheminInstalle(); DeleteFileW((moi+L".old").c_str()); DeleteFileW((moi+L".new").c_str());
    if (lstrcmpiW(moi.c_str(),la.c_str())) {
        int q=MessageBoxW(0,L"Installer My Voice sur ce PC ?\n\nTu auras une icône sur le bureau, et les mises à jour se feront toutes seules.",L"My Voice",MB_YESNOCANCEL|MB_ICONQUESTION);
        if (q==IDCANCEL) return 0;
        if (q==IDYES) { if (installer()) { CloseHandle(gMutex); lancer(la,L""); return 0; } MessageBoxW(0,L"L'installation n'a pas marché. My Voice s'ouvre sans être installé.",L"My Voice",MB_ICONWARNING); }
    }
    GdiplusStartupInput gi; ULONG_PTR gt; GdiplusStartup(&gt,&gi,0);
    BOOL an=1; SystemParametersInfoW(SPI_GETCLIENTAREAANIMATION,0,&an,0); gAnime=an; srand(7);
    for (auto& f:gNeige) f={(float)(rand()%LARG),(float)(rand()%690),.8f+(rand()%10)*.13f,14.f+rand()%22,(float)(rand()%7)};
    wchar_t p[MAX_PATH]; if (SUCCEEDED(SHGetFolderPathW(0,CSIDL_APPDATA,0,0,p))) { gIni=wstring(p)+L"\\MyVoice"; CreateDirectoryW(gIni.c_str(),0); gIni+=L"\\reglages.ini"; CopyFileW((wstring(p)+L"\\MaVoix\\reglages.ini").c_str(),gIni.c_str(),1); }
    WNDCLASSW c={}; c.style=CS_DROPSHADOW; c.lpfnWndProc=proc; c.hInstance=hi; c.lpszClassName=L"MyVoice"; c.hIcon=LoadIconW(hi,MAKEINTRESOURCEW(1)); RegisterClassW(&c);
    chargerVoix(); dimensionner(); RECT z; SystemParametersInfoW(SPI_GETWORKAREA,0,&z,0); int l=S(LARG), h=S(HAUT);
    gWnd=CreateWindowExW(WS_EX_APPWINDOW,L"MyVoice",L"My Voice",WS_POPUP|WS_SYSMENU|WS_MINIMIZEBOX,(z.left+z.right-l)/2,(z.top+z.bottom-h)/2,l,h,0,0,hi,0);
    DWORD coins=2; DwmSetWindowAttribute(gWnd,33,&coins,sizeof coins);      // coins arrondis (Windows 11)
    ma_backend b=ma_backend_wasapi; gCtxOk=ma_context_init(&b,1,nullptr,&gCtx)==MA_SUCCESS;
    charger(); gAvant=GetTickCount(); gAuto=lireAuto(); gAuDemarrage=wcsstr(GetCommandLineW(),L"/demarrage")!=0; rendre(); gBarre=RegisterWindowMessageW(L"TaskbarCreated"); if (lireIni(L"icone")!=L"16") { ecrireIni(L"icone",L"16"); SHChangeNotify(SHCNE_ASSOCCHANGED,SHCNF_IDLIST,0,0); }      // nouveau logo : Windows rafraîchit celui du bureau
    poserIcone(); if (!gAuDemarrage) ShowWindow(gWnd,montrer); SetTimer(gWnd,1,33,0);
    gDebut=GetTickCount64(); if (gAuDemarrage) attendreMicro(); else if (wcsstr(GetCommandLineW(),L"/marche")) demarrer(); CloseHandle(CreateThread(0,0,filMaj,0,0,0));
    MSG m; while (GetMessageW(&m,0,0,0)>0) { TranslateMessage(&m); DispatchMessageW(&m); }
    GdiplusShutdown(gt); return 0;
}
