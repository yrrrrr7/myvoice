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
enum { D_RIEN,D_ETOILES,D_NEIGE,D_BULLES,D_LUCIOLES,D_PETALES,D_BRAISES,D_PAILLETTES,D_CODE,D_NEON,D_SOLEIL,D_NOEL,NB_DECORS };
const wchar_t* DECORS[NB_DECORS]={L"Aucun",L"Étoiles",L"Neige",L"Bulles",L"Lucioles",L"Pétales",L"Braises",L"Paillettes",L"Code",L"Néon",L"Soleil",L"Noël"};
struct Theme { wstring nom; Color haut,bas,carte,survol,bord,texte,doux,accent,surAccent,lueur,accent2,amb1,amb2; int decor; };
Color hx(unsigned v, int a=255) { return Color(a,v>>16&255,v>>8&255,v&255); }
const int NB_FIXES=12;      // l'ordre ne change jamais (il est enregistré chez chacun) ; on ajoute à la fin
const int ORDRE[NB_FIXES]={2,0,1,3,4,5,6,7,8,9,10,11};      // ordre d'affichage : Noël d'abord
std::vector<Theme> gThemes={      // accent2 : bas des dégradés ; amb1, amb2 : lumières d'ambiance du fond
 {L"Sombre",hx(0x18181A),hx(0x080809),hx(0x1F1F22),hx(0x2C2C30),hx(0x3A3A3F),hx(0xF5F5F6),hx(0xA6A6AD),hx(0xF1F1F3),hx(0x121214),hx(0xE2E2E6),hx(0xB4B4BB),hx(0x6E6E76),hx(0x55555C),D_ETOILES},
 {L"Clair",hx(0xFFFFFF),hx(0xECECEF),hx(0xFFFFFF),hx(0xF3F3F5),hx(0xDADADF),hx(0x18181B),hx(0x5E5E67),hx(0x2E2E33),hx(0xFFFFFF),hx(0x8E8E98),hx(0x0C0C0E),hx(0xD3D3DA),hx(0xC9C9D1),D_RIEN},
 {L"Noël",hx(0x0A1A38),hx(0x1D4470),hx(0x154A38),hx(0x1E6049),hx(0x2F7A5E),hx(0xFFFBF2),hx(0xC9DCEB),hx(0xD9273A),hx(0xFFFFFF),hx(0xFFC857),hx(0xAE1828),hx(0xFFC857),hx(0xFFC857),D_NOEL},
 {L"Océan",hx(0x0B6A8C),hx(0x04222F),hx(0x0A3B4D),hx(0x115066),hx(0x1E6A82),hx(0xF1FBFD),hx(0xA9D3DD),hx(0x35D6C8),hx(0x04252B),hx(0x7FF0E4),hx(0x159C9A),hx(0x46C6DA),hx(0x0D7F8F),D_BULLES},
 {L"Forêt",hx(0x16352B),hx(0x081510),hx(0x17352A),hx(0x21493A),hx(0x33604D),hx(0xF3F8EE),hx(0xAFC7B4),hx(0xC9DE6B),hx(0x18230B),hx(0xE6F58A),hx(0x8FAE3C),hx(0x4F8F68),hx(0x2C5B3F),D_LUCIOLES},
 {L"Coucher de soleil",hx(0x7A2632),hx(0x2B0F14),hx(0x45191E),hx(0x5C2427),hx(0x7C3831),hx(0xFFF5EA),hx(0xF0C0A4),hx(0xFF9A3D),hx(0x2E1005),hx(0xFFC46B),hx(0xE8612E),hx(0xFF8A3D),hx(0xB23A2E),D_SOLEIL},
 {L"Sakura",hx(0xFFF3F5),hx(0xF9D9E0),hx(0xFFFFFF),hx(0xFFEAEE),hx(0xF0C6CF),hx(0x40202A),hx(0x7F5561),hx(0xD13F67),hx(0xFFFFFF),hx(0xF58CA6),hx(0xB02A50),hx(0xFFC2CF),hx(0xFFD9C9),D_PETALES},
 {L"Volcan",hx(0x241110),hx(0x0B0504),hx(0x271412),hx(0x3B1D18),hx(0x5A2B20),hx(0xFFF2EA),hx(0xD0A596),hx(0xFF5A1F),hx(0x240800),hx(0xFF8A3A),hx(0xD0310E),hx(0xC23A12),hx(0x7A1F0C),D_BRAISES},
 {L"Noir et or",hx(0x191611),hx(0x080705),hx(0x1E1A13),hx(0x2C261A),hx(0x4B3F25),hx(0xFBF4E3),hx(0xB9AB8A),hx(0xE6BE62),hx(0x1C1404),hx(0xF6D98C),hx(0xB0842C),hx(0x7D6227),hx(0x54421C),D_PAILLETTES},
 {L"Néon",hx(0x07131A),hx(0x030608),hx(0x0A1B23),hx(0x0F2B37),hx(0x17485A),hx(0xEFFCFF),hx(0x8FBFCC),hx(0x16E0F5),hx(0x021A1F),hx(0x5CF0FF),hx(0x0A9DB8),hx(0x0C6A80),hx(0x0A4352),D_NEON},
 {L"Code",hx(0x07120B),hx(0x020503),hx(0x0A1A10),hx(0x112B1A),hx(0x1C4A2C),hx(0xE9FFEF),hx(0x8CC4A0),hx(0x35E06C),hx(0x021A0A),hx(0x6CFF9B),hx(0x149A42),hx(0x135C2E),hx(0x0B3A1C),D_CODE},
 {L"Arctique",hx(0xDDF0FA),hx(0xF4FAFD),hx(0xFFFFFF),hx(0xE8F4FA),hx(0xBFD9E6),hx(0x12303F),hx(0x4B6B7B),hx(0x1C7FB0),hx(0xFFFFFF),hx(0x6CC4EA),hx(0x125F88),hx(0xFFFFFF),hx(0xB9E0F2),D_NEIGE}};
// Thèmes créés par l'utilisateur : six couleurs et un décor, le reste est calculé.
struct Perso { wstring nom; unsigned c[6]; int decor; };      // haut, bas, cartes, boutons, texte, lumières
const wchar_t* COULEURS[6]={L"Fond en haut",L"Fond en bas",L"Cartes",L"Boutons",L"Texte",L"Lumières"};
const int MAX_THEMES=6; std::vector<Perso> gPersos; Perso gBrouillon; Theme gEssai; int gEdit=-2, gSlot=0; float gTsl[3]={0,0,0}; bool gCorrige=false, gSaisie=false;      // gEdit : -2 rien, -1 nouveau, sinon le thème modifié
struct Voix { wstring id, nom; double hauteur=0, config=0, basses=0, volume=0, bruit=-50, clean=0; bool robot=false; int icone=0; bool perso=false; };
std::vector<Voix> gVoix;
wstring gId;     // dernière voix choisie, pour départager deux voix identiques
struct Curseur { const wchar_t *cle,*nom,*unite; double mini,maxi,pas; double Reglages::*val; };
const Curseur CUR[5]={{L"config",L"Effet config",L"%",0,100,5,&Reglages::config},{L"hauteur",L"Hauteur de la voix",L"demi-tons",-12,12,.5,&Reglages::hauteur},
                {L"basses",L"Basses",L"dB",-12,12,.5,&Reglages::basses},{L"volume",L"Volume",L"dB",-20,20,.5,&Reglages::volume},
                {L"bruit",L"Coupe-bruit",L"dB",-60,-20,1,&Reglages::bruit}};
enum { Z_FERMER=1,Z_REDUIRE,Z_REGLAGES,Z_START,Z_MICRO,Z_SORTIE,Z_CASQUE,Z_ECOUTE,Z_ACTIF,Z_NORMAL,Z_MAJ,Z_THEME,Z_AIDE=15,Z_GARDER=16,Z_EFFACER,Z_NOUVELLE,Z_DEFAUT,Z_VOIX=20,Z_CUR=40,Z_RECAL=46,Z_AUTO,Z_ITEM=50,Z_TH=150,Z_MODIF=170,Z_SLOT=180,Z_DEC=186,Z_RAPIDE=200,Z_CARRE=212,Z_TEINTE,Z_NOMT,Z_TGARDER,Z_TANNULER,Z_TSUPPR,Z_CREER,Z_THEMES,Z_MAX=220 };
struct Zone { int id; Rf r; };
std::vector<Zone> gZones;
HWND gWnd; wstring gIni, gEtat; int gDpi=96, gTheme=2, gPage=0, gSurvol=0, gFocus=0, gTire=-1, gListe=0, gDefile=0;
int gChoix[3]={-1,-1,-1};                       // micro, sortie, casque
bool gSilence=false; int gCalib=-1; bool gSale=true, gFigeSale=true, gMarche=false, gEcoutes=false, gClavier=false, gAnime=true, gSuivi=false;
float gChaud[Z_MAX]={0}, gLueur=0, gNiv=0, gT=0; DWORD gAvant=0;
HDC gMem=0; DWORD *gPix=0,*gCouche=0,*gFondPix=0,*gCible=0; int gFondTheme=-1;
struct Flocon { float x,y,r,v,p; } gNeige[46];
const Theme& T() { return gEdit>-2?gEssai:gThemes[gTheme]; }
bool noel() { return T().decor==D_NOEL; }
bool clairT() { Color c=T().texte; return c.GetR()*299+c.GetG()*587+c.GetB()*114<128000; }      // fond clair : ombres douces, encre foncée
bool decorVit() { return gAnime&&T().decor>D_ETOILES; }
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
unsigned val(Color c) { return c.GetR()<<16|c.GetG()<<8|c.GetB(); }
double lumi(unsigned c) { double r=0; const double k[3]={.0722,.7152,.2126}; for (int i=0;i<3;i++) { double v=(c>>(8*i)&255)/255.; r+=k[i]*(v<=.04045?v/12.92:std::pow((v+.055)/1.055,2.4)); } return r; }
double contraste(unsigned a, unsigned b) { double x=lumi(a), y=lumi(b); return (std::max(x,y)+.05)/(std::min(x,y)+.05); }
unsigned melU(unsigned a, unsigned b, float t) { return val(mel(hx(a),hx(b),t)); }
Theme deriver(const Perso& p) {      // le texte reste lisible quelles que soient les couleurs choisies
    unsigned h=p.c[0], b=p.c[1], k=p.c[2], x=p.c[4]; gCorrige=false;
    auto pire=[&](unsigned t){ return std::min(contraste(t,h),std::min(contraste(t,b),contraste(t,k))); };
    for (int i=0;i<20&&std::max(pire(0),pire(0xFFFFFF))<5;i++) { b=melU(b,h,.12f); k=melU(k,h,.12f); gCorrige=true; }
    if (std::max(pire(0),pire(0xFFFFFF))<4.5) { unsigned v=lumi(h)>.18?0xFFFFFF:0; for (int i=0;i<20&&std::max(pire(0),pire(0xFFFFFF))<4.5;i++) { h=melU(h,v,.1f); b=melU(b,v,.1f); k=melU(k,v,.1f); } }
    unsigned v=pire(0)>pire(0xFFFFFF)?0:0xFFFFFF; for (int i=0;i<24&&pire(x)<4.5;i++) { x=melU(x,v,.15f); gCorrige=true; }
    bool cl=lumi(k)>.3; unsigned o=cl?0:0xFFFFFF, a=p.c[3], l=p.c[5], d=x; for (int i=0;i<8;i++) { unsigned e=melU(d,h,.06f); if (pire(e)<4.5) break; d=e; }
    unsigned a2=melU(a,0,.2f), sa=std::min(contraste(0x0E0E10,a),contraste(0x0E0E10,a2))>=std::min(contraste(0xFFFFFF,a),contraste(0xFFFFFF,a2))?0x0E0E10:0xFFFFFF;
    return {p.nom,hx(h),hx(b),hx(k),hx(melU(k,o,cl?.06f:.09f)),hx(melU(k,o,cl?.16f:.2f)),hx(x),hx(d),hx(a),hx(sa),hx(l),hx(a2),hx(l),hx(a),p.decor};
}
void garderTheme() { ecrireIni(L"theme",gTheme<NB_FIXES?std::to_wstring(gTheme):L"c"+std::to_wstring(gTheme-NB_FIXES)); }
void refaireThemes() { gThemes.resize(NB_FIXES); for (auto& p:gPersos) gThemes.push_back(deriver(p)); }
void garderPersoThemes() {
    for (int i=0;i<MAX_THEMES;i++) { wchar_t k[16], t[160]=L""; swprintf(k,16,L"theme%d",i+1); if (i<(int)gPersos.size()) { auto& p=gPersos[i]; swprintf(t,160,L"%06x|%06x|%06x|%06x|%06x|%06x|%d|%ls",p.c[0],p.c[1],p.c[2],p.c[3],p.c[4],p.c[5],p.decor,p.nom.c_str()); } WritePrivateProfileStringW(L"MaVoix",k,*t?t:0,gIni.c_str()); }
}
void lireThemes() {
    gPersos.clear(); for (int i=1;i<=MAX_THEMES;i++) { wchar_t k[16]; swprintf(k,16,L"theme%d",i); wstring t=lireIni(k); Perso p; int n=0; if (swscanf(t.c_str(),L"%x|%x|%x|%x|%x|%x|%d|%n",&p.c[0],&p.c[1],&p.c[2],&p.c[3],&p.c[4],&p.c[5],&p.decor,&n)<7||n<=0) continue;
        for (auto& c:p.c) c&=0xFFFFFF; if (p.decor<0||p.decor>=NB_DECORS) p.decor=0; p.nom=t.substr(std::min<size_t>(n,t.size()),18); if (p.nom.empty()) p.nom=L"Mon thème"; gPersos.push_back(p); }
    refaireThemes(); wstring t=lireIni(L"theme"); if (t.empty()) return; int v=t[0]==L'c'?NB_FIXES+_wtoi(t.c_str()+1):_wtoi(t.c_str()); gTheme=v>=0&&v<(int)gThemes.size()?v:2;
}
void versTsl(unsigned c) {      // garde la teinte quand la couleur est grise
    float r=(c>>16&255)/255.f, g=(c>>8&255)/255.f, b=(c&255)/255.f, M=std::max(r,std::max(g,b)), m=std::min(r,std::min(g,b)), d=M-m; gTsl[2]=M; gTsl[1]=M>0?d/M:0;
    if (d>0) { float h=M==r?(g-b)/d:M==g?2+(b-r)/d:4+(r-g)/d; gTsl[0]=h<0?h+6:h; }
}
unsigned teinte(float h, float s, float v) { auto f=[&](float n){ float k=std::fmod(n+h,6.f); return (unsigned)(255*(v-v*s*std::max(0.f,std::min(1.f,std::min(k,4-k))))+.5f); }; return f(5)<<16|f(3)<<8|f(1); }
void essayer() { gEssai=deriver(gBrouillon); gFondTheme=-1; gSale=true; }
void choisirSlot(int i) { gSlot=i; versTsl(gBrouillon.c[i]); }
void editer(int i) {      // nouveau : on part des couleurs du thème affiché
    if (i<0) { auto& t=gThemes[gTheme]; gBrouillon={L"Mon thème",{val(t.haut),val(t.bas),val(t.carte),val(t.accent),val(t.texte),val(t.lueur)},t.decor}; if (!gPersos.empty()) gBrouillon.nom+=L" "+std::to_wstring(gPersos.size()+1); } else { gBrouillon=gPersos[i]; gTheme=NB_FIXES+i; }
    gEdit=i<0?-1:i; gSaisie=false; choisirSlot(3); gPage=4; essayer();
}
void oublierTheme() { gSaisie=false; if (gEdit==-2) return; gEdit=-2; gFondTheme=-1; gSale=true; }      // pas enregistré : retour au thème d'avant
void charger() {
    appareils(lireIni(L"micro"),lireIni(L"sortie"),lireIni(L"casque"));
    gReglages.actif=lireIni(L"actif")!=L"0"; lireThemes();
}
void sauver() {
    ecrireIni(L"micro",nomChoix(0)); ecrireIni(L"sortie",nomChoix(1)); ecrireIni(L"casque",nomChoix(2));
    ecrireIni(L"actif",gReglages.actif?L"1":L"0"); garderTheme(); ecrireIni(L"voix",gId);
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
    z(Z_FERMER,418,9,30,30); z(Z_REDUIRE,384,9,30,30); z(Z_REGLAGES,340,9,30,30); if (gMajPrete&&gPage<3) z(Z_MAJ,gPage?204:138,9,gPage?124:102,30);
    if (gListe) {
        gZones.clear(); Rf c=champListe(gListe); int n=(int)table(gListe-Z_MICRO).size();
        for (int i=0;i<std::min(n,VUS);i++) z(Z_ITEM+i+gDefile,c.X+5,c.Y+c.Height+11+i*38,c.Width-10,38);
        return;
    }
    if (gPage<3) {} else if (gPage==3) {
        z(Z_CREER,24,73,412,38);
        for (int k=0;k<(int)gThemes.size();k++) { float x=24+(k%3)*140, y=121+(k/3)*102; if (k>=NB_FIXES) z(Z_MODIF+k-NB_FIXES,x+102,y+5,25,25); z(Z_TH+(k<NB_FIXES?ORDRE[k]:k),x,y,132,95); }
    } else {
        z(Z_NOMT,24,152,412,34); for (int i=0;i<6;i++) z(Z_SLOT+i,24+(i%3)*140,196+(i/3)*40,132,34); z(Z_CARRE,24,280,412,130); z(Z_TEINTE,24,420,412,22);
        for (int i=0;i<12;i++) z(Z_RAPIDE+i,24+i*34.9f,450,28,24); for (int i=0;i<NB_DECORS;i++) z(Z_DEC+i,24+(i%4)*104.f,502+(i/4)*34,100,28);
        z(Z_TGARDER,24,626,202,40); z(Z_TANNULER,234,626,202,40); if (gEdit>=0) z(Z_TSUPPR,24,674,412,34);
    }
    if (gPage==0) {
        z(Z_THEMES,246,9,86,30); z(Z_START,172,98,116,116); z(Z_MICRO,24,322,412,42);
        for (int i=0;i<(int)gVoix.size();i++) z(Z_VOIX+i,24+(i%3)*140,380+(i/3)*72,132,64);
        z(Z_NORMAL,24,524+gBas,412,42); z(Z_ECOUTE,24,578+gBas,412,36); z(Z_AIDE,24,624+gBas,412,40);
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
void ombre(Graphics& g, Rf r, float d) { if (!clairT()) return; for (int k=4;k>0;k--) { Rf o=r; o.Offset(0,3); o.Inflate(k*1.5f,k*1.5f); boite(g,o,d+k*3.f,Color(9,20,20,28),Color(0,0,0,0)); } }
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
void sol(Graphics& g, float y0, float creux, Color haut, Color bas) { PointF p[7]={{-5,y0+4},{70,y0-creux},{130,y0+2},{230,y0+creux},{330,y0+2},{390,y0-creux},{465,y0+4}}; GraphicsPath q; q.AddBeziers(p,7); q.AddLine(PointF(465,y0),PointF(465,HAUT+5.f)); q.AddLine(PointF(465,HAUT+5.f),PointF(-5,HAUT+5.f)); q.CloseFigure(); LinearGradientBrush b(PointF(0,y0-creux-2),PointF(0,HAUT+6.f),haut,bas); g.FillPath(&b,&q); }
void decorNoel(Graphics& g) {
    for (int k=0;k<60;k++) { float a=(k*37%100)/100.f; halo(g,(float)(k*97%LARG),(float)((k*151+30)%(gPage?HAUT:235)),1.4f+a*1.7f,hx(0xFFFFFF),.25f+.5f*a); }
    if (gPage==0) {
        halo(g,398,112,90,hx(0xFFF1C9),.45f); rond(g,hx(0xFFF6DC),398,112,21,21); rond(g,hx(0xEFE0B8),391,107,4.5f,4); rond(g,hx(0xEFE0B8),404,117,3.5f,3); rond(g,hx(0xEFE0B8),402,102,2.5f,2.2f);
        for (int k=0;k<9;k++) sapinLoin(g,k*58-6.f,232.f+(k%2)*4,34.f+(k*7%5)*5);
        bool v=gEdit==-2&&gTheme==2; auto& t=T(); sol(g,236,9,v?hx(0x33608C):mel(t.haut,t.bas,.6f),v?hx(0x122C4E):t.bas); sapin(g,42,246,112,true); sapin(g,96,240,64,false); sapin(g,424,246,96,true); sapin(g,374,240,58,false);
        cadeau(g,62,250,17,0xD9273A,0xFFD76A); cadeau(g,81,252,13,0x2F9E6E,0xFFFFFF); bonhomme(g,350,250,46);
    } else { float b=(float)HAUT; bool v=gEdit==-2&&gTheme==2; auto& t=T(); sol(g,b-44,8,v?hx(0x4B7BA8):mel(t.bas,t.haut,.5f),v?hx(0x1D4470):t.bas); if (HAUT>=800||gPage==2) { sapin(g,40,b-12,gPage==1?66:92,true); sapin(g,88,b-10,gPage==1?42:56,false); sapin(g,424,b-12,gPage==1?60:84,true); } cadeau(g,366,b-8,17,0xD9273A,0xFFD76A); cadeau(g,386,b-6,13,0x2F9E6E,0xFFFFFF); }
}
// ---- les autres décors : tout est dessiné avec les couleurs du thème, donc ils marchent aussi dans les thèmes perso
void polygone(Graphics& g, Color c, std::initializer_list<PointF> p) { SolidBrush b(c); g.FillPolygon(&b,p.begin(),(INT)p.size()); }
void sapinPlat(Graphics& g, Color c, float x, float y, float h) { SolidBrush b(c); for (int k=0;k<4;k++) { float l=h*(.11f+.055f*k), t=y-h+k*h*.21f; PointF p[3]={{x,t},{x-l,t+h*.4f},{x+l,t+h*.4f}}; g.FillPolygon(&b,p,3); } }
void fleur(Graphics& g, float x, float y, float r, Color c, Color coeur) { SolidBrush b(c); for (int k=0;k<5;k++) { float a=k*1.2566f+x; g.FillEllipse(&b,x+r*.62f*std::cos(a)-r*.5f,y+r*.62f*std::sin(a)-r*.5f,r,r); } rond(g,coeur,x,y,r*.24f,r*.24f); }
void decorFond(Graphics& g) {
    auto& t=T(); int d=t.decor; bool c=clairT(); Color nuit=c?mel(t.haut,t.accent,.22f):mel(t.haut,hx(0),.45f), blanc=hx(0xFFFFFF), terre=c?mel(t.haut,t.accent,.16f):mel(nuit,hx(0),.3f);
    if (d==D_ETOILES||(d==D_LUCIOLES&&!c)||d==D_NEON) for (int k=0;k<46;k++) { float a=(k*37%100)/100.f; halo(g,(float)(k*97%LARG),(float)((k*151+40)%(d==D_ETOILES?HAUT:225)),1.6f+a*1.6f,c?t.accent:blanc,.10f+.30f*a); }
    if (gPage) return;
    if (d==D_NEIGE) {      // montagnes enneigées
        Color a=mel(t.haut,t.accent,c?.22f:.18f), b=mel(t.haut,t.accent,c?.38f:.32f), n=mel(blanc,t.haut,c?0:.25f);
        polygone(g,a,{{-10,250},{60,128},{112,196},{150,150},{232,250}}); polygone(g,a,{{250,250},{330,140},{368,186},{420,118},{480,210},{480,250}});
        polygone(g,n,{{60,128},{38,166},{50,160},{60,170},{72,158},{86,162}}); polygone(g,n,{{420,118},{396,151},{408,147},{419,157},{431,146},{446,153}}); polygone(g,n,{{330,140},{312,165},{322,161},{331,169},{346,160}});
        polygone(g,b,{{-10,254},{20,190},{92,254}}); polygone(g,b,{{372,254},{446,184},{480,214},{480,254}}); sol(g,240,8,mel(t.haut,blanc,c?.75f:.22f),t.bas);
    } else if (d==D_BULLES) {      // rayons, fond marin, algues et coraux
        for (int k=0;k<5;k++) { float x=40+k*98.f, l=16+(k*13%22); SolidBrush b(Color(c?30:15,255,255,255)); PointF p[4]={{x,0},{x+l,0},{x+l+60-k*32.f,262},{x-l+30-k*32.f,262}}; g.FillPolygon(&b,p,4); }
        Color loin=mel(t.haut,nuit,.5f), pres=mel(t.bas,t.haut,.25f); polygone(g,loin,{{-5,260},{-5,206},{30,196},{62,220},{104,232},{130,260}}); polygone(g,loin,{{332,260},{360,226},{398,214},{432,190},{465,200},{465,260}}); sol(g,240,9,pres,t.bas);
        for (int k=0;k<9;k++) { float x=k<5?14+k*17.f:382+(k-5)*18.f, h=40+(k*29%46); Pen n(mel(t.accent,nuit,.35f+(k%3)*.12f),5-(k%2)*1.2f); n.SetStartCap(LineCapRound); n.SetEndCap(LineCapRound); g.DrawBezier(&n,x,250.f,x+12,250-h*.35f,x-12,250-h*.65f,x+5,250-h); }
        Color co=mel(hx(0xFF7A5C),t.haut,.12f); Pen n(co,6); n.SetStartCap(LineCapRound); n.SetEndCap(LineCapRound); g.DrawBezier(&n,104.f,252.f,104.f,236.f,96.f,232.f,95.f,220.f); g.DrawBezier(&n,104.f,246.f,110.f,238.f,117.f,236.f,118.f,226.f); g.DrawLine(&n,104,250,105,216); g.DrawLine(&n,362,252,360,232); g.DrawLine(&n,361,244,370,234);
    } else if (d==D_LUCIOLES) {      // forêt en trois plans
        halo(g,392,104,96,mel(t.lueur,blanc,.5f),.4f); rond(g,mel(t.lueur,blanc,.65f),392,104,19,19); if (!c) rond(g,mel(t.haut,mel(t.lueur,blanc,.5f),.16f),400,99,16.5f,16.5f);
        for (int k=0;k<13;k++) sapinPlat(g,mel(t.haut,t.lueur,.13f),k*38-4.f,240.f,62.f+(k*31%5)*9); for (int k=0;k<10;k++) if (k<4||k>5) sapinPlat(g,mel(t.haut,nuit,.35f),k*52-8.f,248.f,84.f+(k*17%4)*13);
        for (float x:{8.f,62.f,402.f,452.f}) sapinPlat(g,c?mel(t.haut,t.accent,.42f):terre,x,258,128+std::fmod(x,31.f)); sol(g,242,8,terre,t.bas);
    } else if (d==D_PETALES) {      // branches de cerisier
        Color bois=c?hx(0x7A4B45):mel(hx(0x8A5A50),t.haut,.2f), f1=mel(t.lueur,blanc,.45f), f2=mel(t.lueur,blanc,.15f), co=mel(t.accent,hx(0xFFD27A),.35f);
        auto br=[&](float e, PointF a, PointF b, PointF q, PointF z){ Pen n(bois,e); n.SetStartCap(LineCapRound); n.SetEndCap(LineCapRound); g.DrawBezier(&n,a,b,q,z); };
        br(8,{470,84},{430,92},{400,100},{366,86}); br(4.5f,{366,86},{346,80},{338,92},{318,86}); br(4,{410,95},{398,116},{380,120},{372,140}); br(3.5f,{438,90},{430,122},{436,140},{420,164}); br(7,{-10,196},{24,184},{50,196},{84,176}); br(3.5f,{84,176},{100,168},{108,172},{120,160}); br(3.5f,{36,188},{42,166},{56,158},{58,140});
        const float F[26][3]={{452,86,11},{432,100,9},{416,84,12},{398,100,10},{382,84,11},{362,94,9},{348,80,11},{330,92,9},{316,82,10},{400,116,10},{386,122,8},{374,138,11},{432,122,10},{436,142,8},{420,162,11},{448,108,8},{8,188,11},{26,196,9},{40,180,11},{58,194,9},{74,176,11},{92,176,8},{106,166,10},{122,158,10},{46,160,9},{58,140,11}};
        for (int k=0;k<26;k++) fleur(g,F[k][0],F[k][1],F[k][2],k%3?f1:f2,co);
    } else if (d==D_BRAISES) {      // volcan
        Color r1=c?mel(t.haut,t.accent,.3f):mel(t.haut,hx(0),.35f), r2=mel(t.haut,t.accent,.07f); halo(g,72,150,120,t.accent,.55f); halo(g,400,176,80,t.accent,.3f);
        polygone(g,r2,{{290,260},{376,184},{390,188},{404,182},{480,246},{480,260}}); polygone(g,r1,{{-60,262},{46,150},{60,157},{76,154},{94,149},{196,262}});
        auto lave=[&](std::initializer_list<PointF> p, float e){ Pen a(hx(0xFF5A1F),e), b(hx(0xFFC25A),e*.4f); for (Pen* q:{&a,&b}) { q->SetStartCap(LineCapRound); q->SetEndCap(LineCapRound); q->SetLineJoin(LineJoinRound); g.DrawCurve(q,p.begin(),(INT)p.size()); } };
        lave({{70,156},{66,176},{78,194},{70,214},{82,240}},5); lave({{86,153},{98,172},{106,186},{122,206}},3.6f); lave({{54,155},{44,172},{38,186}},3.2f); lave({{390,188},{388,204},{396,220}},3); halo(g,70,152,34,hx(0xFFB04A),.9f); halo(g,390,186,18,hx(0xFFB04A),.7f);
        sol(g,246,5,terre,t.bas);
    } else if (d==D_PAILLETTES) {      // rayons art déco autour du bouton
        for (int k=0;k<24;k++) { float a=(k+.5f)*15*(float)PI/180, r=k%2?150.f:190.f; Pen n(alpha(t.accent,k%2?.10f:.17f),1.2f); g.DrawLine(&n,230+96*std::cos(a),156+96*std::sin(a),230+r*std::cos(a),156+r*std::sin(a)); }
        for (int k=0;k<3;k++) { float r=100+k*7.f; Pen n(alpha(t.accent,.26f-k*.07f),1); g.DrawEllipse(&n,230-r,156-r,2*r,2*r); }
        for (float q:{-1.f,1.f}) for (int k=0;k<4;k++) { Pen n(alpha(t.accent,.34f-k*.07f),1.3f); float x=230+q*(214-k*11), y=90+k*11.f; PointF p[3]={{x,250.f-k*11},{x,y},{x-q*34,y}}; g.DrawLines(&n,p,3); }
    } else if (d==D_NEON) {      // soleil rayé et horizon
        GraphicsPath p; p.AddEllipse(Rf(124,64,212,212)); Region z(Rf(0,0,LARG,236)); for (int k=0;k<6;k++) z.Exclude(Rf(100,170+k*12.f,260,2.5f+k*.9f)); g.SetClip(&z); LinearGradientBrush b(PointF(0,60),PointF(0,240),hx(0xFFC04A),hx(0xFF3B5C)); if (!c) halo(g,230,170,170,hx(0xFF5A5A),.3f); g.FillPath(&b,&p); g.ResetClip();
        LinearGradientBrush s(PointF(0,235),PointF(0,340),mel(t.haut,hx(0),c?.08f:.55f),t.haut); g.FillRectangle(&s,0,236,LARG,103); Pen n(t.lueur,2); g.DrawLine(&n,0,236,LARG,236);
    } else if (d==D_SOLEIL) {      // soleil sur la mer
        LinearGradientBrush ciel(PointF(0,-1),PointF(0,238),Color(0,255,150,70),hx(c?0xFFC890:0xF0803C,c?170:190)); g.FillRectangle(&ciel,0,0,LARG,236); halo(g,230,200,230,hx(0xFFC46B),.55f); rond(g,hx(0xFFD98A),230,190,104,104);
        for (int k=0;k<5;k++) { float x=(float)((k*131+20)%420), y=92+(k*37%80); SolidBrush b(hx(0xFFE2B8,52)); GraphicsPath q; arrondi(q,Rf(x-40,y,92+(k%3)*24.f,7),7); arrondi(q,Rf(x-16,y-6,50,7),7); g.FillPath(&b,&q); }
        LinearGradientBrush mer(PointF(0,235),PointF(0,HAUT+6.f),c?mel(t.haut,hx(0xFFB070),.35f):mel(hx(0x9A3526),t.haut,.5f),t.bas); g.FillRectangle(&mer,0,236,LARG,HAUT); polygone(g,mel(t.haut,hx(0),.4f),{{-5,238},{-5,206},{26,196},{58,214},{94,222},{128,238}}); polygone(g,mel(t.haut,hx(0),.4f),{{344,238},{384,218},{420,208},{465,188},{465,238}});
    }
}
void decorVivant(Graphics& g) {      // ce qui bouge, derrière les cartes
    auto& t=T(); int d=t.decor; bool c=clairT();
    if (d==D_NEIGE) { SolidBrush b(c?alpha(t.lueur,.6f):hx(0xFFFFFF,170)); for (auto& f:gNeige) g.FillEllipse(&b,f.x+6*std::sin(f.p+f.y*.02f),f.y,f.r*2.2f,f.r*2.2f); }
    else if (d==D_BULLES) {
        if (gPage==0) for (int k=0;k<4;k++) { float v=16+k*7.f, s=k%2?-1.f:1.f, q=std::fmod(gT*v+k*170,540.f)-40, x=s>0?q:LARG-q, y=84+k*37+5*std::sin(gT*1.3f+k), e=8.f+(k*5%7); Color f=mel(k%2?hx(0xFFB45C):t.lueur,t.haut,.25f); rond(g,f,x,y,e,e*.55f); float w=2*std::sin(gT*8+k); polygone(g,f,{{x-s*e*.8f,y},{x-s*e*1.6f,y-e*.5f+w},{x-s*e*1.6f,y+e*.5f+w}}); rond(g,hx(0x10201F),x+s*e*.5f,y-e*.12f,1.2f,1.2f); }
        Pen n(alpha(c?t.accent:hx(0xFFFFFF),.42f),1.1f); SolidBrush b(alpha(hx(0xFFFFFF),.13f)); for (int k=0;k<34;k++) { auto& f=gNeige[k]; float r=f.r*3.1f, x=f.x+7*std::sin(f.p+f.y*.03f); g.FillEllipse(&b,x-r,f.y-r,2*r,2*r); g.DrawEllipse(&n,x-r,f.y-r,2*r,2*r); g.DrawArc(&n,x-r*.6f,f.y-r*.6f,r*1.2f,r*1.2f,190,70); }
    } else if (d==D_LUCIOLES) for (int k=0;k<24;k++) { auto& f=gNeige[k]; float x=f.x+34*std::sin(gT*.32f+f.p*2), y=std::fmod(f.y,330.f)+22*std::sin(gT*.45f+f.p*3)+40, a=std::max(0.f,std::sin(gT*1.4f+f.p*5)); halo(g,x,y,11,t.lueur,.75f*a); halo(g,x,y,3.4f,hx(0xFFFFE6),a); }
    else if (d==D_PETALES) for (int k=0;k<30;k++) { auto& f=gNeige[k]; float a=f.p*60+gT*50*(k%2?1:-1), w=3.2f+f.r*1.7f; GraphicsState e=g.Save(); g.TranslateTransform(f.x+22*std::sin(f.p+f.y*.013f),f.y); g.RotateTransform(a); SolidBrush b(mel(t.lueur,hx(0xFFFFFF),.15f+(k%4)*.13f)); g.FillEllipse(&b,-w,-w*.52f*(.35f+.65f*std::fabs(std::sin(gT*1.3f+f.p))),2*w,w*1.04f); g.Restore(e); }
    else if (d==D_BRAISES) for (int k=0;k<30;k++) { auto& f=gNeige[k]; float x=f.x+12*std::sin(f.p+gT*.9f), a=.5f+.5f*std::sin(gT*3+f.p*4); halo(g,x,f.y,4+f.r*3,t.accent,.5f*a); rond(g,mel(t.accent,hx(0xFFE08A),a),x,f.y,f.r*.8f,f.r*.8f); }
    else if (d==D_PAILLETTES) for (int k=0;k<34;k++) { auto& f=gNeige[k]; float a=std::sin(gT*1.1f+f.p*6); if (a<.05f) continue; float r=(2.5f+f.r*2.4f)*a, x=f.x, y=f.y; Color q=mel(t.lueur,hx(0xFFFFFF),.35f); halo(g,x,y,r*1.5f,t.lueur,.35f*a); polygone(g,q,{{x,y-r},{x+r*.17f,y-r*.17f},{x+r,y},{x+r*.17f,y+r*.17f},{x,y+r},{x-r*.17f,y+r*.17f},{x-r,y},{x-r*.17f,y-r*.17f}}); }
    else if (d==D_CODE&&gPage==0) for (int k=0;k<20;k++) { float v=46+(k*53%60), y0=std::fmod(gT*v+k*97,400.f)-20; for (int n=0;n<8;n++) { float y=y0-n*17; if (y<44||y>238) continue; int h=(int)(y/17)*7+k*13+(n?0:(int)(gT*9)); wchar_t s[2]={L"01<>{}/+=;#$"[h%12],0}; float a=(1-n/8.f)*std::min(1.f,(238-y)/50); ecrire(g,s,Rf(8+k*23.f,y-9,16,18),14,n?alpha(t.accent,.62f*a):alpha(mel(t.lueur,clairT()?hx(0):hx(0xFFFFFF),.6f),a),true,1); } }
    else if (d==D_NEON&&gPage==0) {
        for (int k=0;k<9;k++) { float q=(k+std::fmod(gT*.55f,1.f))/9, y=236+100*q*q; Pen n(alpha(t.lueur,.10f+.32f*q*(1-q)*2),1.2f); g.DrawLine(&n,0.f,y,(float)LARG,y); }
        for (int k=-9;k<=9;k++) { Pen n(alpha(t.lueur,.16f),1.1f); g.DrawLine(&n,230+k*17.f,236.f,230+k*62.f,336.f); }
    } else if (d==D_SOLEIL&&gPage==0) {
        for (int k=0;k<11;k++) { float y=242+k*7.f, l=(78-k*3.f)*(.6f+.4f*std::sin(gT*1.5f+k*2.3f)); Pen n(hx(0xFFD08A,k<1?150:std::max(26,70-k*6)),2); n.SetStartCap(LineCapRound); n.SetEndCap(LineCapRound); float x=230+7*std::sin(gT+k*1.9f); g.DrawLine(&n,x-l,y,x+l,y); }
        for (int k=0;k<4;k++) { float x=std::fmod(gT*13+k*31+(k>1?210:0),560.f)-50, y=88+k*13+4*std::sin(gT+k), a=4*std::sin(gT*5+k); Pen n(mel(t.haut,hx(0),.55f),1.9f); n.SetStartCap(LineCapRound); n.SetEndCap(LineCapRound); g.DrawBezier(&n,x-9,y-a,x-5,y-5,x-2,y-2,x,y); g.DrawBezier(&n,x,y,x+2,y-2,x+5,y-5,x+9,y-a); }
    }
}
void neigeSur(Graphics& g, Rf r, int graine) {      // un peu de neige posée en haut des cartes
    if (!noel()) return; GraphicsPath p; float x=r.X+7, f=r.GetRight()-7, y=r.Y; std::vector<PointF> v; v.push_back(PointF(f,y+1)); int n=std::max(4,(int)((f-x)/17)); float pas=(f-x)/n;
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
    if (noel()) decorNoel(g); else { bool c=clairT(); halo(g,30,60,360,T().amb1,c?.42f:.30f); halo(g,450,(float)HAUT-90,380,T().amb2,c?.40f:.20f); decorFond(g); }
    gFondTheme=gTheme*8+gPage;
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
    if (noel()) { pereNoel(g,x,y,on,niv,h); return; }
    float r=58; Color c1=mel(mel(T().carte,T().survol,h),T().accent,on), c2=mel(T().carte,T().accent2,on);
    LinearGradientBrush b(PointF(0,y-r-1),PointF(0,y+r+1),mel(c1,hx(0xFFFFFF),clairT()&&on<.5f?0:.12f),c2); g.FillEllipse(&b,x-r,y-r,2*r,2*r);
    Pen p(mel(T().accent,T().lueur,on),2); g.DrawEllipse(&p,x-r,y-r,2*r,2*r);
    Color ic=mel(clairT()?T().accent:T().texte,T().surAccent,on); Pen k(ic,5); k.SetStartCap(LineCapRound); k.SetEndCap(LineCapRound);
    g.DrawArc(&k,x-19,y-17,38.f,38.f,-52,284); g.DrawLine(&k,x,y-24,x,y-3);
}
void animer(Graphics& g) {
    if (noel()) {
        if (gPage==0) traineau(g); SolidBrush b(hx(0xFFFFFF,170)); for (auto& f:gNeige) g.FillEllipse(&b,f.x+6*std::sin(f.p+f.y*.02f),f.y,f.r*2,f.r*2);
        guirlande(g);
    } else decorVivant(g);
    if (gPage==0) boutonMarche(g);
}
struct Vignette { std::vector<DWORD> pix; int l=0,h=0; }; std::map<int,Vignette> gVignettes; bool gVigSale=true;
void vignette(int i) {      // le vrai haut de la fenêtre, en petit ; -1 : le thème en cours de création
    int dpi=gDpi, th=gTheme, pg=gPage, ed=gEdit, fd=gFondTheme; DWORD *fp=gFondPix, *ci=gCible; float lu=gLueur, ni=gNiv, ch=gChaud[Z_START], t=gT;
    gDpi=std::max(40,gDpi*58/100); if (i>=0) { gTheme=i; gEdit=-2; } gPage=0; gLueur=1; gNiv=.35f; gChaud[Z_START]=0; gT=12.4f;
    auto& v=gVignettes[i]; v.l=S(LARG); v.h=S(HAUT); v.pix.assign((size_t)v.l*v.h,0); gFondPix=v.pix.data(); peindreFond(); gCible=gFondPix;
    { Bitmap bm(v.l,v.h,v.l*4,PixelFormat32bppPARGB,(BYTE*)gFondPix); Graphics g(&bm); g.ScaleTransform(gDpi/96.f,gDpi/96.f); g.SetSmoothingMode(SmoothingModeAntiAlias); g.SetPixelOffsetMode(PixelOffsetModeHalf); g.SetTextRenderingHint(TextRenderingHintAntiAlias); animer(g); }
    gDpi=dpi; gTheme=th; gPage=pg; gEdit=ed; gFondTheme=fd; gFondPix=fp; gCible=ci; gLueur=lu; gNiv=ni; gChaud[Z_START]=ch; gT=t;
}
void montrerVignette(Graphics& g, int i, Rf r, float d) {
    if (!gVignettes.count(i)) vignette(i); auto& v=gVignettes[i]; Bitmap bm(v.l,v.h,v.l*4,PixelFormat32bppRGB,(BYTE*)v.pix.data()); GraphicsPath p; arrondi(p,r,d); GraphicsState e=g.Save(); g.SetClip(&p); g.SetInterpolationMode(InterpolationModeHighQualityBicubic);
    float k=v.l/(float)LARG, h=LARG*r.Height/r.Width; g.DrawImage(&bm,r,0,18*k,(REAL)v.l,h*k,UnitPixel); g.Restore(e);
}
const unsigned RAPIDES[12]={0xFFFFFF,0x9A9AA2,0x101012,0xE5323E,0xFF7A1F,0xFFC93C,0x43C463,0x14B8A6,0x2FA8F5,0x1E4FD0,0xFF6FA0,0x8A5A3A};
void pageThemes(Graphics& g) {
    auto& t=T(); if (gVigSale) { gVignettes.clear(); gVigSale=false; }
    { Rf r=zone(Z_CREER); bool plein_=(int)gPersos.size()>=MAX_THEMES; plein(g,r,20); if (gChaud[Z_CREER]>.02f) boite(g,r,20,alpha(hx(0xFFFFFF),.14f*gChaud[Z_CREER]),Color(0,0,0,0)); ecrire(g,plein_?L"6 thèmes créés, c'est le maximum":L"Créer mon propre thème",r,14.5f,t.surAccent,true,1); }
    for (int i=0;i<(int)gThemes.size();i++) {
        Rf r=zone(Z_TH+i); auto& q=gThemes[i]; bool a=i==gTheme; float h=gChaud[Z_TH+i]; ombre(g,r,16);
        if (a) for (int k=3;k>0;k--) { Rf o=r; o.Inflate(k*2.f,k*2.f); boite(g,o,16+k*4.f,alpha(t.lueur,.12f),Color(0,0,0,0)); }
        boite(g,r,16,q.carte,Color(0,0,0,0)); { GraphicsState e=g.Save(); g.SetClip(Rf(r.X,r.Y,r.Width,71)); montrerVignette(g,i,Rf(r.X,r.Y,r.Width,82),16); g.Restore(e); }
        ecrire(g,q.nom,Rf(r.X+6,r.Y+71,r.Width-12,24),12.5f,q.texte,a,1); GraphicsPath p; arrondi(p,r,16); Pen n(a?mel(t.texte,t.accent,.15f):mel(t.bord,t.texte,h*.7f),a?2.4f:1.2f); g.DrawPath(&n,&p);
        if (a) { rond(g,t.accent,r.X+17,r.Y+17,9.5f,9.5f); trait(g,t.surAccent,2,{{r.X+13,r.Y+17},{r.X+16,r.Y+20.5f},{r.X+21.5f,r.Y+13.5f}}); }
        if (i>=NB_FIXES) { Rf m=zone(Z_MODIF+i-NB_FIXES); float x=m.X+12.5f, y=m.Y+12.5f; rond(g,mel(q.carte,q.survol,gChaud[Z_MODIF+i-NB_FIXES]),x,y,12.5f,12.5f); trait(g,q.texte,3.2f,{{x-3,y+3},{x+4,y-4}}); trait(g,q.texte,1.4f,{{x-5.5f,y+5.5f},{x-3,y+3}}); }
    }
}
void pageCreer(Graphics& g) {
    auto& t=T(); auto rien=Color(0,0,0,0); vignette(-1); montrerVignette(g,-1,Rf(24,70,132,72),16); { GraphicsPath p; arrondi(p,Rf(24,70,132,72),16); Pen n(t.bord,1.2f); g.DrawPath(&n,&p); }
    for (int k=0;k<2;k++) { Rf r(164+k*140,70,132,72); if (k) plein(g,r,20); else { ombre(g,r,20); boite(g,r,20,t.carte,t.bord); } Color c=k?t.surAccent:t.texte; icone(g,k?7:0,r.X+66,r.Y+27,c); ecrire(g,k?L"Voix choisie":L"Autre voix",Rf(r.X+4,r.Y+44,r.Width-8,20),13,c,k,1); }
    { Rf r=zone(Z_NOMT); boite(g,r,16,mel(t.carte,t.survol,gChaud[Z_NOMT]),gSaisie?t.accent:t.bord); ecrire(g,L"Nom",Rf(r.X+16,r.Y,50,r.Height),14,t.doux); ecrire(g,gBrouillon.nom+(gSaisie?L"|":L""),Rf(r.X+62,r.Y,r.Width-76,r.Height),14.5f,t.texte,true); }
    for (int i=0;i<6;i++) { Rf r=zone(Z_SLOT+i); bool a=i==gSlot; boite(g,r,16,mel(t.carte,t.survol,a?1:gChaud[Z_SLOT+i]),a?t.texte:t.bord); rond(g,hx(gBrouillon.c[i]),r.X+18,r.Y+17,9,9); Pen n(t.doux,1); g.DrawEllipse(&n,r.X+9,r.Y+8,18.f,18.f); ecrire(g,COULEURS[i],Rf(r.X+34,r.Y,r.Width-38,r.Height),12.5f,t.texte,a); }
    { Rf r=zone(Z_CARRE); GraphicsPath p; arrondi(p,r,16); SolidBrush b(hx(teinte(gTsl[0],1,1))); g.FillPath(&b,&p); LinearGradientBrush bl(PointF(r.X-1,0),PointF(r.GetRight()+1,0),hx(0xFFFFFF),hx(0xFFFFFF,0)), no(PointF(0,r.Y-1),PointF(0,r.GetBottom()+1),hx(0,0),hx(0)); g.FillPath(&bl,&p); g.FillPath(&no,&p); Pen n(t.bord,1); g.DrawPath(&n,&p);
      float x=r.X+8+gTsl[1]*(r.Width-16), y=r.Y+8+(1-gTsl[2])*(r.Height-16); rond(g,hx(gBrouillon.c[gSlot]),x,y,8,8); Pen o(hx(0,120),4.4f), w(hx(0xFFFFFF),2.4f); g.DrawEllipse(&o,x-8,y-8,16.f,16.f); g.DrawEllipse(&w,x-8,y-8,16.f,16.f); }
    { Rf r=zone(Z_TEINTE); r.Y+=3; r.Height-=6; GraphicsPath p; arrondi(p,r,16); LinearGradientBrush b(PointF(r.X-1,0),PointF(r.GetRight()+1,0),hx(0xFF0000),hx(0xFF0000)); Color c[7]; REAL q[7]; for (int k=0;k<7;k++) { c[k]=hx(teinte(k%6,1,1)); q[k]=k/6.f; } b.SetInterpolationColors(c,q,7); g.FillPath(&b,&p);
      float x=r.X+8+gTsl[0]/6*(r.Width-16), y=r.Y+8; rond(g,hx(teinte(gTsl[0],1,1)),x,y,9,9); Pen o(hx(0,120),4.4f), w(hx(0xFFFFFF),2.4f); g.DrawEllipse(&o,x-9,y-9,18.f,18.f); g.DrawEllipse(&w,x-9,y-9,18.f,18.f); }
    for (int i=0;i<12;i++) { Rf r=zone(Z_RAPIDE+i); r.Inflate(gChaud[Z_RAPIDE+i],gChaud[Z_RAPIDE+i]); boite(g,r,12,hx(RAPIDES[i]),t.doux); }
    ecrire(g,L"Décor animé",Rf(26,479,300,20),13,t.doux);
    for (int i=0;i<NB_DECORS;i++) { Rf r=zone(Z_DEC+i); bool a=i==gBrouillon.decor; if (a) plein(g,r,14); else boite(g,r,14,mel(t.carte,t.survol,gChaud[Z_DEC+i]),t.bord); ecrire(g,DECORS[i],r,12.5f,a?t.surAccent:t.texte,a,1); }
    if (gCorrige) ecrire(g,L"J'ai ajusté un peu tes couleurs pour que le texte reste lisible.",Rf(24,603,412,18),12,t.doux,false,1); (void)rien;
}
void dessiner(Graphics& g) {
    auto& t=T(); placer();
    { const float a[5]={-9.5f,-6,-2,-6,-9.5f}, h[5]={19,8,8.5f,8,19}; for (int k=0;k<5;k++) { GraphicsPath p; arrondi(p,Rf(22+k*5.4f,24+a[k],3.4f,h[k]),3.4f); SolidBrush b(noel()?t.lueur:t.texte); g.FillPath(&b,&p); } }      // le M du logo
    int ch=choisie(); ecrire(g,gPage==4?wstring(L"Mon thème"):gPage==3?wstring(L"Thèmes"):gPage==2?wstring(L"On ne t'entend pas ?"):gPage&&ch>=0?gVoix[ch].nom:wstring(L"My Voice"),Rf(54,8,gPage==0?84:gMajPrete?145:280,32),17,t.texte,true);
    auto rond=[&](int id){ Rf r=zone(id); if (!r.Width) r=Rf(id==Z_FERMER?418:id==Z_REDUIRE?384:340,9,30,30); boite(g,r,16,alpha(id==Z_FERMER?hx(0xD62B3F):t.survol,gChaud[id]),Color(0,0,0,0)); return PointF(r.X+15,r.Y+15); };
    auto plat=[&](int id,const wchar_t* s,bool vif){ Rf r=zone(id); if (!r.Width) return; boite(g,r,16,vif?mel(t.accent,hx(0xFFFFFF),gChaud[id]*.15f):mel(t.carte,t.survol,gChaud[id]),vif?Color(0,0,0,0):t.bord); ecrire(g,s,r,13,vif?t.surAccent:t.texte,vif,1); };
    plat(Z_MAJ,L"Mettre à jour",true);
    PointF c=rond(Z_FERMER); Color cf=mel(t.texte,hx(0xFFFFFF),gChaud[Z_FERMER]); trait(g,cf,1.7f,{{c.X-5,c.Y-5},{c.X+5,c.Y+5}}); trait(g,cf,1.7f,{{c.X+5,c.Y-5},{c.X-5,c.Y+5}});
    c=rond(Z_REDUIRE); trait(g,t.texte,1.7f,{{c.X-5,c.Y+1},{c.X+5,c.Y+1}});
    c=rond(Z_REGLAGES);
    if (gPage) trait(g,t.texte,1.9f,{{c.X+2,c.Y-6},{c.X-4,c.Y},{c.X+2,c.Y+6}});
    else for (int i=0;i<3;i++) { float y=c.Y-6+i*6, k=c.X+(i==1?-3:3); trait(g,t.texte,1.7f,{{c.X-8,y},{c.X+8,y}}); SolidBrush b(t.texte); g.FillEllipse(&b,k-2.8f,y-2.8f,5.6f,5.6f); }
    if (gPage==0) {      // bouton Thèmes, avec une petite palette
        Rf r=zone(Z_THEMES); if (!r.Width) r=Rf(246,9,86,30); boite(g,r,16,mel(t.carte,t.survol,gChaud[Z_THEMES]),mel(t.bord,t.accent,gChaud[Z_THEMES]*.8f)); float x=r.X+17, y=r.Y+15; ::rond(g,t.texte,x,y,8,7.5f); ::rond(g,t.carte,x+4,y+4,2.6f,2.4f); ::rond(g,hx(0xE5323E),x-3.8f,y-.5f,1.7f,1.7f); ::rond(g,hx(0xF0A020),x-.8f,y-4,1.7f,1.7f); ::rond(g,hx(0x2FA8F5),x+3.4f,y-2.4f,1.7f,1.7f); ecrire(g,L"Thèmes",Rf(r.X+29,r.Y,56,30),13,t.texte,true);
    }
    if (gPage==3) pageThemes(g); else if (gPage==4) { pageCreer(g); plat(Z_TGARDER,L"Enregistrer",true); plat(Z_TANNULER,L"Annuler",false); plat(Z_TSUPPR,L"Supprimer ce thème",false); }
    else if (gPage==0) {
        ecrire(g,!gMarche?L"Prêt à parler":gSilence?L"Je n'entends pas ton micro":gCalib>=0?L"Je me règle sur ta voix":gReglages.actif?L"Ta voix est transformée":L"Ta vraie voix, sans effet",Rf(24,243,412,26),18,t.texte,true,1);
        ecrire(g,gMarche&&!gSilence&&gCalib>=0?L"Parle normalement, je m'adapte à ton micro : "+std::to_wstring(gCalib)+L" %":gMarche&&gSilence?L"Il est coupé ou débranché : regarde le bouton du casque et NGENUITY."+wstring():gEtat,Rf(40,270,380,38),13,t.doux,false,1,0,true);
        champ(g,Z_MICRO,L"");
        auto carte=[&](int i, bool tenue) {
            auto p=gPlace.find(gVoix[i].id); Rf r=fente(i); if (p!=gPlace.end()) { r.X=p->second.X; r.Y=p->second.Y; }
            bool a=voixActive(i); float h=gGlisse?0:gChaud[Z_VOIX+i];
            if (tenue) {      // soulevée : un peu plus grande, avec son ombre
                r.Inflate(3*gLeve,2*gLeve); for (int k=6;k>0;k--) { Rf o=r; o.Offset(0,7*gLeve); o.Inflate(k*2.f,k*2.f); boite(g,o,20+k*4.f,hx(0,(int)(15*gLeve)),Color(0,0,0,0)); }
            }
            if (a) for (int k=4;k>0;k--) { Rf o=r; o.Inflate(k*2.f,k*2.f); boite(g,o,20+k*4.f,alpha(noel()?t.accent:t.lueur,.08f),Color(0,0,0,0)); }
            if (a) { plein(g,r,20); if (tenue) boite(g,r,20,Color(0,0,0,0),t.lueur); } else { ombre(g,r,20); boite(g,r,20,mel(t.carte,t.survol,tenue?1:h),tenue?t.lueur:mel(t.bord,t.accent,h*.8f)); }
            neigeSur(g,r,(int)gVoix[i].nom.size()*7+gVoix[i].icone); Color k=a?t.surAccent:t.texte; icone(g,gVoix[i].icone,r.X+r.Width/2,r.Y+23,k); ecrire(g,gVoix[i].nom,Rf(r.X+4,r.Y+38,r.Width-8,20),13,k,a,1);
            float v=tenue?1:h; if (v>.05f) { SolidBrush b(alpha(a?t.surAccent:t.doux,v*.8f)); for (int n=0;n<6;n++) g.FillEllipse(&b,r.GetRight()-16+(n%2)*5,r.Y+9+(n/2)*5,2.6f,2.6f); }     // poignée
        };
        if (gGlisse) { Rf f=fente(gPris); GraphicsPath p; arrondi(p,f,20); Pen n(alpha(t.lueur,.55f),1.5f); REAL dash[2]={3,3}; n.SetDashPattern(dash,2); g.DrawPath(&n,&p); }
        for (int i=0;i<(int)gVoix.size();i++) if (!(gGlisse&&i==gPris)) carte(i,false);
        {   // voix brute, sans aucun effet
            Rf r(24,524+gBas,412,42); bool a=!gReglages.actif; float h=gChaud[Z_NORMAL];
            if (a) for (int k=4;k>0;k--) { Rf o=r; o.Inflate(k*2.f,k*2.f); boite(g,o,20+k*4.f,alpha(noel()?t.accent:t.lueur,.08f),Color(0,0,0,0)); }
            if (a) plein(g,r,20); else { ombre(g,r,20); boite(g,r,20,mel(t.carte,t.survol,h),mel(t.bord,t.accent,h*.8f)); }
            neigeSur(g,r,11); ecrire(g,L"Sans config (ma vraie voix)",r,14,a?t.surAccent:t.texte,a,1);
        }
        interrupteur(g,Z_ECOUTE,L"M'entendre dans mon casque",gEcoutes);
        { Rf r(24,624+gBas,412,40); ombre(g,r,18); boite(g,r,18,mel(t.carte,t.survol,gChaud[Z_AIDE]),mel(t.bord,t.accent,gChaud[Z_AIDE]*.8f)); ecrire(g,L"On ne t'entend pas ?",r,14,t.texte,true,1); }
        if (gGlisse) carte(gPris,true);
    } else if (gPage==2) {
        int v=choisie(); wstring nom=gReglages.actif&&v>=0?L"« "+gVoix[v].nom+L" »":L"ta vraie voix"; float y=112;
        auto section=[&](const wchar_t* s){ ecrire(g,s,Rf(26,y,408,24),15.5f,t.texte,true); y+=32; };
        auto controle=[&](bool ok, const wstring& oui, const wstring& non){
            SolidBrush b(ok?hx(clairT()?0x1E8E4E:0x4CC97F):hx(clairT()?0xC62828:0xFF6B6B)); g.FillEllipse(&b,26.f,y+1,20.f,20.f); Color c=clairT()?hx(0xFFFFFF):hx(0x10201A);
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
            float h=gTire==i?1:gChaud[Z_CUR+i]; halo(g,x,y,22,t.lueur,.5f*h); SolidBrush b(clairT()?t.accent:hx(0xFFFFFF)); g.FillEllipse(&b,x-8,y-8,16.f,16.f);
        }
        interrupteur(g,Z_ACTIF,L"Effet activé (coupe pour ta vraie voix)",gReglages.actif);
        bool m=modifiee(); plat(Z_GARDER,m?L"Enregistrer":L"Enregistré",m); plat(Z_DEFAUT,L"Remettre par défaut",false); plat(Z_NOUVELLE,L"Créer une nouvelle voix",false); plat(Z_EFFACER,L"Supprimer cette voix",false); plat(Z_RECAL,L"Refaire le calibrage",false); interrupteur(g,Z_AUTO,L"Lancer au démarrage du PC",gAuto);
    }
    if (gListe) {
        Rf c=champListe(gListe); int k=gListe-Z_MICRO, n=(int)table(k).size(), v=std::min(n,VUS); Rf r(c.X,c.Y+c.Height+6,c.Width,v*38+10.f);
        for (int i=5;i>0;i--) { Rf o=r; o.Offset(0,3); o.Inflate(i*2.f,i*2.f); boite(g,o,16+i*4.f,hx(0,14),Color(0,0,0,0)); }
        boite(g,r,18,mel(t.carte,clairT()?hx(0xFFFFFF):t.bas,.15f),t.accent);
        for (int i=gDefile;i<gDefile+v;i++) { Rf q=zone(Z_ITEM+i); bool a=i==gChoix[k]; boite(g,q,12,alpha(t.survol,gSurvol==Z_ITEM+i?1.f:0.f),Color(0,0,0,0)); ecrire(g,table(k)[i].nom,Rf(q.X+12,q.Y,q.Width-44,q.Height),14,t.texte,a); if (a) { float x=q.GetRight()-20,y=q.Y+19; trait(g,noel()?t.lueur:t.accent,2.2f,{{x-5,y},{x-1,y+4},{x+6,y-4}}); } }
        if (n>v) { SolidBrush b(alpha(t.doux,.6f)); float H=v*38.f; g.FillRectangle(&b,r.GetRight()-5,r.Y+5+H*gDefile/n,2.f,H*v/n); }
    }
    if (gClavier&&gFocus) { Rf r=zone(gFocus); if (r.Width) { r.Inflate(3,3); GraphicsPath p; arrondi(p,r,gFocus==Z_START?122:22); Pen n(t.texte,2); g.DrawPath(&n,&p); } }
}
void rendre() {
    if (gFondTheme!=gTheme*8+gPage) peindreFond();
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
    int rang=std::max(2,((int)gVoix.size()+2)/3); gBas=(rang-2)*72; HAUT=std::max(738,682+gBas); gSale=true; gVigSale=true;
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
void retour() { oublierEssai(); if (gPage==4) { oublierTheme(); gPage=3; gVigSale=true; } else gPage=0; }
void prendre(int id) {
    if (id>=Z_ITEM&&id<Z_TH) { int k=gListe-Z_MICRO; bool autre=gChoix[k]!=id-Z_ITEM; gChoix[k]=id-Z_ITEM; fermerListe(); majEtat(); if (autre&&gMarche) demarrer(); return; }
    if (id>=Z_VOIX&&id<Z_VOIX+(int)gVoix.size()) { mettreVoix(id-Z_VOIX); return; }
    if (id!=Z_NOMT) gSaisie=false;
    if (id>=Z_TH&&id<Z_TH+(int)gThemes.size()) { gTheme=id-Z_TH; garderTheme(); return; }
    if (id>=Z_MODIF&&id<Z_MODIF+(int)gPersos.size()) { editer(id-Z_MODIF); return; }
    if (id>=Z_SLOT&&id<Z_SLOT+6) { choisirSlot(id-Z_SLOT); return; }
    if (id>=Z_DEC&&id<Z_DEC+NB_DECORS) { gBrouillon.decor=id-Z_DEC; essayer(); return; }
    if (id>=Z_RAPIDE&&id<Z_RAPIDE+12) { gBrouillon.c[gSlot]=RAPIDES[id-Z_RAPIDE]; versTsl(gBrouillon.c[gSlot]); essayer(); return; }
    switch (id) {
    case Z_FERMER: PostMessageW(gWnd,WM_CLOSE,0,0); break;
    case Z_REDUIRE: ShowWindow(gWnd,SW_MINIMIZE); break;
    case Z_REGLAGES: if (gPage) retour(); else gPage=1; break;
    case Z_THEMES: gPage=3; gVigSale=true; break;
    case Z_CREER: if ((int)gPersos.size()<MAX_THEMES) editer(-1); break;
    case Z_NOMT: gSaisie=true; break;
    case Z_TANNULER: retour(); break;
    case Z_TGARDER: { while (!gBrouillon.nom.empty()&&gBrouillon.nom.back()==L' ') gBrouillon.nom.pop_back(); if (gBrouillon.nom.empty()) gBrouillon.nom=L"Mon thème"; int i=gEdit; if (i<0) { i=(int)gPersos.size(); gPersos.push_back(gBrouillon); } else gPersos[i]=gBrouillon; oublierTheme(); garderPersoThemes(); refaireThemes(); gTheme=NB_FIXES+i; garderTheme(); gPage=3; gVigSale=true; break; }
    case Z_TSUPPR: if (gEdit>=0) { gPersos.erase(gPersos.begin()+gEdit); oublierTheme(); garderPersoThemes(); refaireThemes(); gTheme=2; garderTheme(); gPage=3; gVigSale=true; } break;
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
void couleur(float x, float y) {      // carré : saturation et lumière ; barre : teinte
    auto b=[](float v){ return std::min(1.f,std::max(0.f,v)); }; Rf c(24,280,412,130);
    if (gTire==100) { gTsl[1]=b((x-c.X-8)/(c.Width-16)); gTsl[2]=1-b((y-c.Y-8)/(c.Height-16)); } else { gTsl[0]=std::min(5.999f,6*b((x-c.X-8)/(c.Width-16))); if (gTsl[1]<.05f||gTsl[2]<.05f) { gTsl[1]=std::max(gTsl[1],.75f); gTsl[2]=std::max(gTsl[2],.8f); } }
    gBrouillon.c[gSlot]=teinte(gTsl[0],gTsl[1],gTsl[2]); essayer();
}
void tirer(float x, float y) { if (gTire>=100) { couleur(x,y); return; } auto& c=CUR[gTire]; regler(gTire,c.mini+(c.maxi-c.mini)*(x-34)/392); }
bool touche(WPARAM k) {
    if (gPris>=0) { if (k==VK_ESCAPE) lacher(true); return true; }
    if (gSaisie) { if (k==VK_RETURN||k==VK_ESCAPE||k==VK_TAB) gSaisie=false; return true; }      // on tape le nom du thème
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
    if (k==VK_ESCAPE&&gPage) { retour(); return true; }
    if ((gFocus==Z_CARRE||gFocus==Z_TEINTE)&&gPage==4&&(k==VK_LEFT||k==VK_RIGHT||k==VK_UP||k==VK_DOWN)) { gTire=gFocus==Z_CARRE?100:101; float x=32+396*(gTire==100?gTsl[1]:gTsl[0]/6), y=288+114*(1-gTsl[2]); couleur(x+(k==VK_RIGHT?8:k==VK_LEFT?-8:0),y+(k==VK_DOWN?6:k==VK_UP?-6:0)); gTire=-1; return true; }
    if (k==VK_TAB) {
        placer(); int n=(int)gZones.size(), i=-1; for (int j=0;j<n;j++) if (gZones[j].id==gFocus) i=j;
        bool av=GetKeyState(VK_SHIFT)>=0; if (i<0) i=av?2:0; i=(i+(av?1:n-1))%n; gFocus=gZones[i].id; return true;
    }
    if (k==VK_RETURN||k==VK_SPACE) { if (gFocus&&(gFocus<Z_CUR||gFocus==Z_RECAL||gFocus==Z_AUTO||(gFocus>=Z_TH&&gFocus!=Z_CARRE&&gFocus!=Z_TEINTE))&&zone(gFocus).Width) prendre(gFocus); return true; }
    if ((k==VK_LEFT||k==VK_RIGHT)&&gFocus>=Z_CUR&&gFocus<Z_CUR+5) { int i=gFocus-Z_CUR; regler(i,gReglages.*CUR[i].val+(k==VK_RIGHT?1:-1)*CUR[i].pas); return true; }
    return false;
}
bool avancer() {
    static int repos=0; bool bouge=gMarche||decorVit()||gLueur>.005f||gNiv>.005f;
    DWORD m=GetTickCount(); float d=std::min(.1f,(m-gAvant)/1000.f); gAvant=m; if (gAnime) gT+=d;
    for (int i=1;i<Z_MAX;i++) { float c=i==gSurvol?1:0; if (std::fabs(c-gChaud[i])>.01f) bouge=gFigeSale=true; else if (gChaud[i]!=c) { gChaud[i]=c; bouge=gFigeSale=true; } gChaud[i]+=(c-gChaud[i])*std::min(1.f,d*14); }
    gLueur+=((gMarche?1:0)-gLueur)*std::min(1.f,d*8);
    float n=gMoteur?std::min(1.f,gMoteur->niveau*2.6f):0; gNiv+=(n-gNiv)*std::min(1.f,d*(n>gNiv?24:9));
    if (animerCartes(d)) bouge=gFigeSale=true;
    if (decorVit()) { int q=T().decor; if (q!=D_LUCIOLES&&q!=D_PAILLETTES) { bool haut=q==D_BULLES||q==D_BRAISES; for (auto& f:gNeige) { f.y+=(haut?-1.15f:1.f)*f.v*d; if (f.y>HAUT) { f.y=-6; f.x=(float)(rand()%LARG); } else if (haut&&f.y<-12) { f.y=HAUT+8.f; f.x=(float)(rand()%LARG); } } } }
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
void quitter() { oublierEssai(); oublierTheme(); sauver(); arreterAudio(); if (gMutex) CloseHandle(gMutex); gMutex=0; ShowWindow(gWnd,SW_HIDE); retirerIcone(); ExitProcess(0); }      // l'icône en dernier : la retirer peut prendre un moment
void rangerFenetre() {
    oublierEssai(); oublierTheme(); gTire=-1; gPage=0; fermerListe(); lacher(true); sauver(); ShowWindow(gWnd,SW_HIDE);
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
        if (gPris>=0) glisser(x,y); else if (gTire>=0) tirer(x,y); else { int s=sous(x,y); if (s||!gListe) gSurvol=s; }
        return 0;
    case WM_MOUSELEAVE: gSuivi=false; if (!gListe) gSurvol=0; return 0;
    case WM_SETCURSOR: if (LOWORD(b)==HTCLIENT) { POINT p; GetCursorPos(&p); ScreenToClient(w,&p); SetCursor(LoadCursor(0,gGlisse?IDC_SIZEALL:sous(p.x*96.f/gDpi,p.y*96.f/gDpi)?IDC_HAND:IDC_ARROW)); return 1; } break;
    case WM_LBUTTONDOWN: {
        gClavier=false; int s=sous(x,y);
        if (gListe&&!s) { fermerListe(); return 0; }
        gFocus=s<Z_ITEM||s>=Z_TH?s:gFocus; if (s!=Z_NOMT) gSaisie=false;
        if (s==Z_CARRE||s==Z_TEINTE) { gTire=s==Z_CARRE?100:101; SetCapture(w); couleur(x,y); } else if (s>=Z_CUR&&s<Z_CUR+5) { gTire=s-Z_CUR; SetCapture(w); tirer(x,y); } else if (s>=Z_VOIX&&s<Z_VOIX+(int)gVoix.size()) { gPris=s-Z_VOIX; gPx=x; gPy=y; SetCapture(w); } else if (s) { prendre(s); placer(); }
        return 0; }
    case WM_LBUTTONUP: case WM_CAPTURECHANGED:
        if (gPris>=0) { int i=gPris; bool g=gGlisse; lacher(m==WM_CAPTURECHANGED); if (!g&&m==WM_LBUTTONUP) prendre(Z_VOIX+i); gSurvol=sous(x,y); return 0; }
        if (gTire>=0) { gTire=-1; if (m==WM_LBUTTONUP) ReleaseCapture(); } return 0;
    case WM_MOUSEWHEEL: if (gListe) { int n=(int)table(gListe-Z_MICRO).size(); gDefile=std::max(0,std::min(std::max(0,n-VUS),gDefile-GET_WHEEL_DELTA_WPARAM(a)/120)); placer(); } return 0;
    case WM_KEYDOWN: if (touche(a)) return 0; break;
    case WM_CHAR: if (gSaisie) { auto& n=gBrouillon.nom; if (a==8) { if (!n.empty()) n.pop_back(); } else if (a>=32&&a!=L'|'&&a!=127&&n.size()<18) n+=(wchar_t)a; gSale=true; } return 0;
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
