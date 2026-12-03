/***************************************************************************
 *   ICORP.H   - include file for Whaven game                              *
 *                                                                         *
 *                                                     12/15/94 Les Bird   *
 ***************************************************************************/

#include "build.h"
#include "pragmas.h"
#include "cache1d.h"
#include "baselayer.h"
#include "mmulti.h"
#include "names.h"
#include "sndmod.h"
#include "les.h"
#include "jeff.h"
#include "raf.h"
#include "whdefs.h"
#include "keydefs.h"



#define   GONZOGSHXR     35
#define   GONZOGSHYR     35
#define   GONZOGHMXR     35
#define   GONZOGHMYR     35
#define   GONZOGSWXR     35
#define   GONZOGSWYR     35
#define   NEWGUYXR       35
#define   NEWGUYYR       35
#define   GONZOCSWXR     35
#define   GONZOCSWYR     35
#define   GONZOCSWATXR   35
#define   GONZOCSWATYR   35
#define   KOBOLDXR       60
#define   KOBOLDYR       60
#define   DEVILXR        50
#define   DEVILYR        50
#define   IMPXR          25
#define   IMPYR          25
#define   MINOTAURXR     64
#define   MINOTAURYR     64
#define   SKELETONXR     35
#define   SKELETONYR     35
#define   GRONHALXR      35
#define   GRONHALYR      35
#define   GRONSWXR       35
#define   GRONSWYR       35
#define   GRONMUXR       35
#define   GRONMUYR       35
#define   WILLOWXR       35
#define   WILLOWYR       35
#define   DEMONXR        38
#define   DEMONYR        41
#define   GUARDIANXR     35
#define   GUARDIANYR     35
#define   KURTXR         35
#define   KURTYR         35
#define   KATIEXR        35
#define   KATIEYR        35

extern int  swingcnt;

struct swingdoor {
     int  wall[8];
     int  sector;
     int  angopen;
     int  angclosed;
     int  angopendir;
     int  ang;
     int  anginc;
     int x[8];
     int y[8];
};

extern
struct swingdoor swingdoor[MAXSWINGDOORS];

//
// plr->flags defines
//

//
// plr->equipment flag values
//

struct inputkeys {
     unsigned run:1;
     unsigned fire:1;
     unsigned use:1;
     unsigned jump:1;
     unsigned crouch:1;
     unsigned cntr:1;
     unsigned usep:1;
     unsigned cast:1;
     unsigned uncast:1;
     unsigned flyup:1;
     unsigned flydn:1;
     unsigned prevp:1;
     unsigned nextp:1;
     unsigned weapon:4;
     unsigned spell:4;
};

typedef struct {
     short angvel, svel, vel, horizvel;
     struct inputkeys keys;
} input;

struct player {
     int x,y,z,ox,oy,oz;
     short ang,oang;
     int horiz,ohoriz;
     int zoom;
     int height;
     int hvel;
     short sector,oldsector,lastsndsector;
     short screensize;
     short spritenum;
     char dimension;
     unsigned int flags;
     int  weapon[MAXWEAPONS],preenchantedweapon[MAXWEAPONS];
     int  ammo[MAXWEAPONS],preenchantedammo[MAXWEAPONS];
     int  orbammo[MAXNUMORBS];
     int  treasure[MAXTREASURES];
     int  orbactive[MAXNUMORBS];
     int  orb[MAXNUMORBS];
     int  potion[MAXPOTIONS];
     int  lvl;
     int score;
     int  health;
     int  maxhealth;
     int  armor;
     int  armortype;
     char onsomething;
     int fallz;
};

extern struct player player[MAXPLAYERS];

struct delayitem {
     void (*func)(int);
     int  item;
     int  timer;
};

extern
struct delayitem delayitem[MAXSECTORS];

struct sectoreffect {
     unsigned int sectorflags;
     int animate;
     int  hi,lo;
     int  delay,delayreset;
};

extern
int  secnt,
     sexref[];

extern
struct sectoreffect sectoreffect[MAXSECTORS];

extern
int  pyrn;

extern
int angvel,
     svel,
     vel,
     horizvel;

#define TICSPERFRAME 3
#define MOVEFIFOSIZ 256

extern input loc;
extern input ffsync[MAXPLAYERS], ssync[MAXPLAYERS];
extern int   movefifoplc, movefifoend[MAXPLAYERS];
extern input baksync[MOVEFIFOSIZ][MAXPLAYERS];

extern
int *animateptr[],
     animategoal[],
     animatevel[],
     animatecnt,
     neartagdist,
     neartaghitdist;

extern
short neartagsector,
     neartagwall,
     neartagsprite;

extern
int lockclock, ototalclock, gotlastpacketclock, ready2send;

extern int xdimgame, ydimgame, bppgame;
extern int forcesetup;
extern int numlevels;
extern int goreon, difficulty;
extern short brightness, gbrightness;

extern int musiclevel;
extern int digilevel;

#define NUMOPTIONS 12
#define NUMKEYS 51
#define XDIM    320
#define YDIM    200

#define KEYFIFOSIZ 64

extern point3d osprite[];
extern int   smoothratio;
extern int shieldpoints;
extern int poisoned;
extern int poisontime;
extern int  shockme;
extern int  svgahealth;
extern int  victor;
extern int  autohoriz;
extern int  svga;
extern char boardname[];
extern char tempboard[];
extern char loadgamename[];
extern int  delaycnt,
            engineinitflag,
            timerinitflag,
            videoinitflag;

extern int synctics;
extern int globhiz, globloz, globhihit, globlohit;
extern char option[NUMOPTIONS];
extern int keys[NUMKEYS], mousekeys[2], joykeys[4];
extern int mouselookmode, mouselook, mousxspeed, mousyspeed;

extern int svgascale, svgaxoff, svgastat, svgaoverstat;

#define MAXMIRRORS 64
extern int sparksx, sparksy, sparksz;
extern int attacktheme, batsnd, cartsnd, lavasnd;
extern short mirrorwall[], mirrorsector[], mirrorcnt;
extern short floormirrorsector[], floormirrorcnt;
extern int godmode;
extern signed char ceilingshadearray[];
extern signed char floorshadearray[];
extern signed char wallshadearray[];
extern int playertorch;
extern int thefirstcone;
extern int dogchewtime;


// b5compat.c
void permanentwritesprite(int thex, int they, short tilenum, signed char shade,
        int cx1, int cy1, int cx2, int cy2, unsigned char dapalnum);
void overwritesprite(int thex, int they, short tilenum, signed char shade,
        char stat, unsigned char dapalnum);
void precache();

// whani.c
void animateobjs(struct player *plr);

// whaven.c
void shutdowngame(void );
void crashgame(char *fmt,...);
void doanimations(void);
int getanimationgoal(int *animptr);
int setanimation(int *animptr,int thegoal,int thevel);
void setdelayfunc(void (*func)(int),int item,int delay);
void dodelayitems(void);
void setup3dscreen(void);
void setupboard(char *fname);
void drawscreen(struct player *plr, int dasmoothratio);
void drawbackground(void);
void setviewport(int screensize);
void playloop(void);
void drawoverheadmap(struct player *plr);
void readpalettetable(void);
int adjusthp(int hp);

// whfx.c
void initlava(void);
void initwater(void);
void warp(int *x, int *y, int *z, short *daang, short *dasector);
void warpsprite(short spritenum);
void sectorsounds(void);
void dofx(void);
void thunder(void);
void thesplash(void);
void makeasplash(int picnum, struct player *plr);
void makemonstersplash(int picnum, int i);
void bats(short k);
void cracks(void);
void lavadryland(void);
void warpfxsprite(int s);
void checkscary(void);
void scary(void);

// whinp.c
void initjstick(void);
void getinput(void);
void syncprocessinput(short snum);
void processinput(struct player *plr);
void nettypeletter(void);
void typeletter(void);
void checkcheat(void);
void dosoundthing(void);

// whmenu.c
void fancyfont(int x,int y,short tilenum,char *string,char pal);
void fancyfontscreen(int x, int y, short tilenum, char *string,char pal);
void fancyfontperm(int x, int y, short tilenum, char *string, char pal);
void svgafullscreenpic(short pic1, short pic2);
int menuscreen(struct player *plr);
void help(void);
void loadsave(struct player *plr);
void quit(void);
void thedifficulty(void);
void startnewgame(struct player *plr);
void loadgame(struct player *plr);
void savegame(struct player *plr);
void savegametext(int select);
int savedgamename(int gn);
int savedgamedat(int gn);
void loadplayerstuff(void);
void screenfx(struct player *plr);
void initpaletteshifts(void);
void startgreenflash(int greentime);
void startblueflash(int bluetime);
void startredflash(int damage);
void startwhiteflash(int bonus);
void updatepaletteshifts(void);
void TEMPSND(void);
void cleanup(void);

// whnet.c
void netcheckargs(int argc, const char * const argv[]);
void netmarkflag(short i);
void netsendmove(void);
void netshootgun(short s, char guntype);
void netdamageactor(short s, short o);
void dropflagstart(short teamno);
void netdropflag(void);
void netgetmove(void);
void netpickmonster(void);
void initmulti(int numplayers);
void netshutdown(void);
void whnetmon(void);
void netrestartplayer(struct player * plr);

// whobj.c
void monitor(void);
void processobjs(struct player *plr);
int potionspace(int vial);
void updatepotion(int vial);
void transformactors(struct player *plr);
void firebreath(int i, int a, int b, int c);
void throwspank(int i);
void castspell(int i);
void skullycastspell(int i);
int checkmedusadist(int i, int x, int y, int z, int lvl);
int checkdist(int i,int x,int y,int z);
void checkspeed(int i,int *dax,int *day,int speed);
int checksight(int i,short *daang);
void checkmove(int i,short *movestat);
void attack(int i);
void makeafire( int i, int firetype);
void explosion( int i, int x, int y, int z, short owner);
void explosion2( int i, int x, int y, int z, short owner);
void trailingsmoke(short i,short ball);
void icecubes( int i, int x, int y, int z, short owner);
int damageactor(int hitobject,int i);
void nukespell(short j);
void medusa(short j);
int movesprite(short spritenum,int dx,int dy,int dz,int ceildist,int flordist,char cliptype);
void newstatus(short sn,int seq);
void trowajavlin(int s);
void throwhalberd(int s);
void monsterweapon(short i);
void madenoise (int val, int x, int y, int z);
void monsternoise(short i);
void randompotion(short i);
void spawnabaddy(short i,short monster);
void spawnapentagram(short sn);
void doobjtimes(void);

// whplr.c
void playerdead(struct player *plr);
void spikeheart(struct player *plr);
void initplayersprite(void);
void autoweaponchange(int dagun);
void weaponchange(struct player *plr, int weaps, int spells, int potiondir);
void potiontext(void);
void plrfireweapon(struct player *plr);
void activatedaorb(struct player *plr);
void plruse(struct player *plr);
void countlevels(void);
void loadnewlevel(int mapon);
void victory(int demoflag);
int startsong(unsigned short);
int loadlevelsongs(int);
void SND_StopMusic(void);
int checkheat(int i);
int checkfacing(int i,int x,int y);
void shieldhit(int hp);
int actormovesprite(short);
void guardianfire(short i,int k,struct player *);
void gonzopike(short);
void newguyarrow(short);
void fireballblast(int);
void spawnhornskull(short);
void deaddude(short);
int isvalidactor(short);
int actoruse(short);
int isActor(int);
void chunksofmeat(struct player *,short,int,int,int,short,short);
void itemtoscreen(int,int,short,signed char,char);
void weaponpowerup(void);
void shards(short,short);
void drawweapons(struct player *plr);
void castaorb( struct player *plr );
void shootgun ( struct player *plr, short daang, char guntype );
void singleshot(short bstatus);
void potionpic(int currentpotion);
void usapotion(struct player *plr);
void orbpic(int currentorb);
void healthpic(int hp);
void armorpic(int arm);
void levelpic(void);
void score(int score);
void goesupalevel(struct player *plr);
int checkweapondist(short i,int x,int y,int z,char guntype);
void updatepics(void);
void captureflagpic(void);
void fragspic(void);
void keyspic(void);
int lvlspellcheck(struct player *plr);
void displayspelltext(void);
void painsound(int xplc,int yplc);
void doplrtimes(void);

// whsmk.c
int smkplayseq(int s);

// whsndmod.c
void SND_DoBuffers(void);
void SND_UnDoBuffers(void);
void SND_Startup(void);
void SND_Shutdown(void);
void SND_Mixer( unsigned short wSource, unsigned short wVolume );
void SND_MenuMusic(int choose);
void SND_StartMusic(unsigned short level);
void SND_SongFlush(void);
void SND_FadeMusic(void );
void SND_Sting(unsigned short sound);
int SND_PlaySound(unsigned short sound,int x,int y,unsigned short Pan,int looptics);
int SND_Sound(unsigned short sound );
void SND_CheckLoops(void);
void SND_StopLoop(int which);
void SND_DIGIFlush(void);
void dolevelmusic(int level);
void playsound_loc(int soundnum,int xplc,int yplc);
void updatesound_loc(void);

// whtag.c
void operatesprite(int s);
void operatesector(int s);
void animatetags(struct player *plr);

// config.c
int loadsetup(const char *fn);
int writesetup(const char *fn);
extern
char displaybuf[50],
     tempbuf[576],
     scorebuf[50],
     healthbuf[50],
     armorbuf[50],
     potionbuf[50],
     boardname[80],
     tempboard[80],
     loadgamename[80],
     scantoasc[128],
     scantoascwithshift[128],
     typemessage[162],
     fancy[41];

#define   ARROWCOUNTLIMIT     100
#define   THROWPIKELIMIT      100

extern
short arrowsprite[ARROWCOUNTLIMIT],
     throwpikesprite[THROWPIKELIMIT];

