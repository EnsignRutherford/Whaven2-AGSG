#define  SND_CALLER
#define  GAME
#include "icorp.h"
#include "fx_man.h"
#include "music.h"
#include <stdlib.h>
#include <string.h>
#include <stdint.h>

#ifdef RENDERTYPEWIN
#include "winlayer.h"
#endif

#define TRUE 1
#define FALSE 0

#ifndef MAX_SAMPLES
#define MAX_SAMPLES 200
#endif

// WH2 song bank layout: 17 song sets (15 levels, 1 spare level slot, menu music)
// of 4 songs each: 0/1 = base themes, 2/3 = attack themes.
#define  NUMLEVELS      17
#define  SONGSPERLEVEL  4

typedef struct
{
	int      handle;
	int      number;
	int      x,y;
	int      looptics;
} SampleType;

struct    soundbuffertype {
     int       users;
     int       offset;
     int       priority;
     void *    cache_ptr;
     int       cache_length;
     unsigned char cache_lock;
};

struct soundbuffertype Samples[MAX_SAMPLES];
SampleType  SampleRay[MAX_ACTIVE_SAMPLES];

SampleType  FXLoopRay[MAX_ACTIVE_FXLOOPS];

extern char tempbuf[];
extern char displaybuf[50];

extern int displaytime;

//JSA SPOOGE
extern int musiclevel;
extern int digilevel;
extern int loopinstuff;
extern int enchantedsoundhandle;

static char *LevelSongPtr[SONGSPERLEVEL];
static int   LevelSongLen[SONGSPERLEVEL];

extern int mapon;

int  oldsong = 0;		// song set (level) currently loaded
int  activesong = -1;	// song within the set currently playing

unsigned short     SD_Started=0;
int     Midi_Loaded,Digi_Loaded;

int     hSoundFile  =  -1;       // Handle for Sound F/X file
int     hSongFile   =  -1;

unsigned int    SongList[1024];

static int transmutehmp(char *filedata);

static void
soundcallback(unsigned int i)
{
     if (i == (unsigned int)-1) return;

     Samples[SampleRay[i].number].users--;
     if( Samples[SampleRay[i].number].users < 0 )
          Samples[SampleRay[i].number].users=0;
     if( Samples[SampleRay[i].number].users == 0 ) {
          Samples[SampleRay[i].number].cache_lock=199;
     }
     SampleRay[i].handle=-1;
     SampleRay[i].number=-1;
}

static void
stoploop(unsigned int i)
{
	if (SampleRay[i].handle >= 0 && FX_SoundActive(SampleRay[i].handle))
		FX_EndLooping(SampleRay[i].handle);
}


void
SND_SetupTables(void)
{
	int i;
	unsigned int    DigiList[1024];

	memset(&Samples, 0, sizeof(Samples));
	if(SoundMode) {
		hSoundFile = kopen4load("joesnd", 0);
		if( hSoundFile < 0 ) {
			crashgame("Couldn't open JOESND");
		}
		klseek(hSoundFile,-(int)sizeof(DigiList),SEEK_END);
		i = kread(hSoundFile,DigiList,sizeof(DigiList));
		if (i != sizeof(DigiList)) {
			crashgame("JOESND is too short");
		}

		for (i=0; i<MAX_SAMPLES; i++) {
			Samples[i].offset = B_LITTLE32(DigiList[i*3])*4096;
			Samples[i].cache_length = B_LITTLE32(DigiList[i*3+1]);
			Samples[i].priority = B_LITTLE32(DigiList[i*3+2]);
		}
	}

	if(MusicMode) {
		// W_SONGS holds the General MIDI arrangement, F_SONGS the FM one. Both use the
		// same layout: HMP songs on 4096 byte pages and a 4096 byte directory of
		// (page,length,priority) triplets at the end of the file.
		hSongFile = kopen4load("w_songs", 0);
		if( hSongFile < 0 ) {
			hSongFile = kopen4load("f_songs", 0);
		}
		if( hSongFile < 0 ) {
			crashgame("Couldn't open W_SONGS!");
		}
		klseek(hSongFile,-(int)sizeof(SongList),SEEK_END);
		i = kread(hSongFile,SongList,sizeof(SongList));
		if (i != sizeof(SongList)) {
			crashgame("W_SONGS is too short");
		}
		for (i=0; i<(int)(sizeof(SongList)/sizeof(SongList[0])); i++) {
			SongList[i] = B_LITTLE32(SongList[i]);
		}
	}
}

//////////////////////////////////////////////////////////////////////////////
//                                                                          //
//    SND_LoadMIDISong(WORD) : Loads an HMP song and converts it to MIDI.   //
//                                                                          //
//////////////////////////////////////////////////////////////////////////////
static char * SND_LoadMIDISong( unsigned short which, int *length )
{
	char * pDataPtr;
	int  wLength, SeekIndex;

	*length = 0;

	if (which >= NUMLEVELS * SONGSPERLEVEL)
		return NULL;

	wLength  = SongList[(which * 3) + 1];
	SeekIndex = ( SongList[(which * 3) + 0] * 4096 );
	if (wLength <= 0)
		return NULL;

	pDataPtr =  malloc( wLength );
	if (!pDataPtr)
		return NULL;

	klseek(hSongFile,SeekIndex,SEEK_SET);
	*length = kread( hSongFile, pDataPtr, wLength );

	if (*length != wLength) {
		free(pDataPtr);
		buildprintf("SND_LoadMIDISong: incomplete file read\n");
		*length = 0;
		return NULL;
	}

	*length = transmutehmp(pDataPtr);
	if (*length <= 0) {
		free(pDataPtr);
		buildprintf("SND_LoadMIDISong: could not convert HMP to MIDI\n");
		*length = 0;
		return NULL;
	}

	return pDataPtr;
}

// Stops the music and releases the songs of the loaded song set.
void
SND_SongFlush(void)
{
	int i;

	activesong = -1;
	if (MusicMode && Midi_Loaded)
		MUSIC_StopSong();

	for (i = 0; i < SONGSPERLEVEL; i++) {
		if (LevelSongPtr[i])
			free(LevelSongPtr[i]);
		LevelSongPtr[i] = NULL;
		LevelSongLen[i] = 0;
	}
}

int
loadlevelsongs(int which)
{
	int i;

	if (!MusicMode || !SD_Started || !Midi_Loaded)
		return (0);

	SND_SongFlush();

	for (i = 0; i < SONGSPERLEVEL; i++) {
		LevelSongPtr[i] = SND_LoadMIDISong(which * SONGSPERLEVEL + i, &LevelSongLen[i]);
	}

	oldsong = which;

	return (LevelSongPtr[0] != NULL);
}

// Plays song 'which' (0..SONGSPERLEVEL-1) of the loaded song set. Songs 0 and 1 are the
// looping base themes, 2 and 3 are the attack themes which play once and are followed
// by a base theme (see checkattacktheme()).
int
startsong(unsigned short which)
{
	int rv;

	if (!MusicMode || !SD_Started || !Midi_Loaded)
		return (0);

	if (which >= SONGSPERLEVEL || !LevelSongPtr[which] || LevelSongLen[which] <= 0)
		return (0);

	MUSIC_StopSong();
	activesong = -1;

	rv = MUSIC_PlaySong(LevelSongPtr[which], LevelSongLen[which],
			(which < 2) ? MUSIC_LoopSong : MUSIC_PlayOnce);
	if (rv != MUSIC_Ok) {
		buildprintf("startsong: could not play song: %s\n", MUSIC_ErrorString(MUSIC_ErrorCode));
		return (0);
	}
	activesong = which;

	if (which < 2)
		attacktheme = 0;

	return (1);
}

// Replaces the SOS song-end callback: when an attack theme has run its course, go
// back to one of the base themes.
static void
checkattacktheme(void)
{
	if (!attacktheme || !MusicMode || !SD_Started || !Midi_Loaded)
		return;
	if (activesong >= 2 && MUSIC_SongPlaying())
		return;

	attacktheme = 0;
	if (activesong >= 2)
		startsong(rand() % 2);
}

void
dolevelmusic(int which)
{
	if (!MusicMode || !SD_Started || !Midi_Loaded)
		return;

	if (which < 0 || which > NUMLEVELS-1) {
		which=0;
	}

	attacktheme = 0;
	loadlevelsongs(which);
	startsong(0);
}

void
SND_MenuMusic(int choose)
{
	// last song set is the menu music
	dolevelmusic(NUMLEVELS - 1);
	(void)choose;
}

//
//  SND_StartMusic() is kept for the older level based interface.
//

void
SND_StartMusic(unsigned short level)
{
	dolevelmusic(level);
}

void
SND_StopMusic(void)
{
	SND_SongFlush();
}

void
SND_FadeMusic(void)
{
	if(!MusicMode)
		return;
//  sosMIDIFadeSong(hSOSSongHandles[BASE_SONG],_SOS_MIDI_FADE_OUT,200,(BYTE)wMIDIVol,(BYTE)0,10);
}

//////////////////////////////////////////////////////////////////////////////
//                                                                          //
//       SND_Startup() : Initialize the digital and music back-ends.        //
//                                                                          //
//////////////////////////////////////////////////////////////////////////////
void
SND_Startup(void)
{
    int err, channels = 2, bitspersample = 16, mixrate = 22050;
    void *initdata = NULL;
    int wIndex;

	if (SD_Started)
		return;

	if(SoundMode) {
		#ifdef RENDERTYPEWIN
		initdata = (void *) win_gethwnd();
		#endif

		err = FX_Init(ASS_AutoDetect, MAX_ACTIVE_SAMPLES, &channels, &bitspersample, &mixrate, initdata);
		if (err != FX_Ok) {
			buildprintf("FX_Init error: %s\n", FX_ErrorString(err));
		} else {
			Digi_Loaded = TRUE;

			FX_SetCallBack(soundcallback);
			FX_SetVolume((digilevel<<4)-1);
		}

		for( wIndex=0; wIndex<MAX_ACTIVE_SAMPLES; wIndex++ ) {
			SampleRay[wIndex].handle = -1;
			SampleRay[wIndex].number = -1;
		}
	}

	if(MusicMode) {
		err = MUSIC_Init(ASS_AutoDetect, "");
		if (err != MUSIC_Ok) {
			buildprintf("MUSIC_Init error: %s\n", MUSIC_ErrorString(err));
		} else {
			Midi_Loaded = TRUE;
		}
		MUSIC_SetVolume((musiclevel<<4)-1);
	}

	// read in offset page list's
	SND_SetupTables();
	SD_Started = 1;
}


//////////////////////////////////////////////////////////////////////////////
//                                                                          //
//       SND_Shutdown() : Un-Initialize the sound and music back-ends.      //
//                                                                          //
//////////////////////////////////////////////////////////////////////////////
void
SND_Shutdown(void)
{

	if (!SD_Started)
		return;

	if( SoundMode && Digi_Loaded )
	{
		SND_DIGIFlush();
		FX_Shutdown();
		Digi_Loaded=FALSE;
	}

	if( hSoundFile >= 0 ) {
		kclose(hSoundFile);
		hSoundFile = -1;
	}
	if( hSongFile >= 0 ) {
		kclose(hSongFile);
		hSongFile = -1;
	}

	if( MusicMode && Midi_Loaded )
	{
		SND_SongFlush();
		MUSIC_Shutdown();
		Midi_Loaded=FALSE;
	}

	SD_Started = 0;

}


//////////////////////////////////////////////////////////////////////////////
//                                                                          //
//       SND_Mixer(WORD wSource,WORD wVolume) : Change Music or SFX Volume  //
//                                                                          //
//////////////////////////////////////////////////////////////////////////////
void
SND_Mixer( unsigned short wSource, unsigned short wVolume )
{
	if(wSource==MIDI) {
		MUSIC_SetVolume((wVolume<<4)-1);
	}

	else {
		FX_SetVolume((wVolume<<4)-1);
	}
}


void
SND_Sting(unsigned short sound)
{
//make sure a sting sound is never 0
	if(!SoundMode)
		return;

	SND_PlaySound(sound,0L,0L,0,0);
}


int
SND_PlaySound(unsigned short sound, int x,int y, unsigned short Pan,int looptics)
{
	unsigned short flag=0;
	int  sqrdist, dx, dy, nr, wIndex;

	if(!SoundMode || !Digi_Loaded)
		return(-1);

	if (Samples[sound].cache_length <= 0)
		return(-1);

	if( ( (x==0)&&(y==0) ) || ( (player[pyrn].x==x)&&(player[pyrn].y == y) ) ) {
		sqrdist = 0;
		Pan=0;
	}
	else {
		dx = klabs(player[pyrn].x-x);
		dy = klabs(player[pyrn].y-y);
		sqrdist = ksqrt(dx*dx+dy*dy) >> 6;

		if(Pan) {
			Pan = 2048 + player[pyrn].ang - getangle(player[pyrn].x-x,player[pyrn].y-y);
			Pan = (Pan & 2047) >> 6;
		}
	}


	if(sound==S_STONELOOP1) {
		for( wIndex=0,flag=0; wIndex<MAX_ACTIVE_SAMPLES; wIndex++ )
			if(sound==SampleRay[wIndex].number)
				return(-1);
	}

	for( wIndex=0,flag=0; wIndex<MAX_ACTIVE_SAMPLES; wIndex++ )
		if( SampleRay[wIndex].handle < 0 || !FX_SoundActive(SampleRay[wIndex].handle) ) {
			flag=1;
			break;
		}

	// WH2 no longer steals a low priority voice for a high priority sound
	if(!flag)
		return(-1);

	Samples[sound].cache_lock = 200;

	if (Samples[sound].cache_ptr == NULL) {
		allocache(&Samples[sound].cache_ptr, Samples[sound].cache_length, &Samples[sound].cache_lock);
		if (Samples[sound].cache_ptr == 0) {
			Samples[sound].cache_lock = 0;
			return -1;
		}
		klseek(hSoundFile,Samples[sound].offset,SEEK_SET);
		nr = kread(hSoundFile,Samples[sound].cache_ptr,Samples[sound].cache_length);
		if (nr != Samples[sound].cache_length) {
			Samples[sound].cache_ptr = NULL;
			Samples[sound].cache_lock = 0;
			return -1;
		}
	}

	SampleRay[wIndex].looptics = looptics;
	if(looptics) {
		SampleRay[wIndex].handle = FX_PlayLoopedRaw(Samples[sound].cache_ptr, Samples[sound].cache_length,
			Samples[sound].cache_ptr, (char*)Samples[sound].cache_ptr+Samples[sound].cache_length-1,
       		11025, 0, 255, 255, 255, 1, wIndex);
	} else {
		SampleRay[wIndex].handle = FX_PlayRaw3D(Samples[sound].cache_ptr, Samples[sound].cache_length,
			11025, 0, Pan, sqrdist, 1, wIndex);
	}
	if (SampleRay[wIndex].handle < 0) {
		if (Samples[sound].users == 0)
			Samples[sound].cache_lock = 199;
	} else {
		Samples[sound].users++;
		SampleRay[wIndex].x = x;
		SampleRay[wIndex].y = y;
		SampleRay[wIndex].number = sound;
		if (looptics>0) setdelayfunc((void(*)(int))stoploop,wIndex,looptics);
	}
	return(SampleRay[wIndex].handle);
}


int
SND_Sound(unsigned short sound )
{
	if(!SoundMode)
		return(-1);
	return(SND_PlaySound(sound,0,0,0,0));

}

void
SND_CheckLoops(void)
{
	int wIndex;

	// special case loops
	if( cartsnd >= 0) {
		SND_StopLoop(cartsnd);
		cartsnd=-1;
	}
	if( lavasnd >= 0 ) {
		SND_StopLoop(lavasnd);
		lavasnd=-1;
	}
	if( batsnd >= 0 ) {
		SND_StopLoop(batsnd);
		batsnd=-1;
	}

	if( enchantedsoundhandle >= 0 ) {
		SND_StopLoop(enchantedsoundhandle);
	}

	// ambient sound array
	for(wIndex=0;wIndex<MAX_AMB_SOUNDS;wIndex++)
	{
		if(ambsoundarray[wIndex].hsound != -1) {
			SND_StopLoop(ambsoundarray[wIndex].hsound);
			ambsoundarray[wIndex].hsound=-1;
		}
	}

	SND_DIGIFlush();

}

void
SND_StopLoop(int which)
{
	int wIndex;

     if (!SoundMode)
          return;

	for( wIndex=0; wIndex<MAX_ACTIVE_SAMPLES; wIndex++ )
		if(which==SampleRay[wIndex].handle)
			break;
	if (wIndex==MAX_ACTIVE_SAMPLES)
		return;

	FX_StopSound(SampleRay[wIndex].handle);
	if (SampleRay[wIndex].number>=0) {
		Samples[SampleRay[wIndex].number].users--;
		if (Samples[SampleRay[wIndex].number].users == 0) {
			Samples[SampleRay[wIndex].number].cache_lock = 199;
		}
	}
	SampleRay[wIndex].looptics = 0;
	SampleRay[wIndex].handle = -1;
	SampleRay[wIndex].number = -1;
}


void
SND_DIGIFlush(void)
{
	int wIndex;

	if(!SoundMode)
		return;

	for( wIndex=0; wIndex<MAX_ACTIVE_SAMPLES; wIndex++ )
	{
		if( SampleRay[wIndex].handle < 0)
			continue;
		FX_StopSound(SampleRay[wIndex].handle);
		if (SampleRay[wIndex].number>=0) {
			Samples[SampleRay[wIndex].number].users--;
			if (Samples[SampleRay[wIndex].number].users == 0) {
				Samples[SampleRay[wIndex].number].cache_lock = 199;
			}
		}
		SampleRay[wIndex].handle = -1;
		SampleRay[wIndex].number = -1;
	}
}



//
//    Sound Location Stuff
//

// JOE START functions called often from external modules

//JSA 3/20/95
//
//    note: soundnum=sound to play; xplc is x location of source; yplc is y loc
//

void
playsound_loc(int soundnum, int xplc, int yplc)
{
	SND_PlaySound(soundnum,xplc,yplc,1,0);
}

void
updatesound_loc(void)
{
	int wIndex;
	unsigned wPan;
	int sqrdist, dx, dy;

	checkattacktheme();

	if(!SoundMode)
		return;

	for(wIndex=0; wIndex<MAX_ACTIVE_SAMPLES; wIndex++)
		if( SampleRay[wIndex].handle >= 0 && FX_SoundActive(SampleRay[wIndex].handle) &&
			SampleRay[wIndex].x && SampleRay[wIndex].y)
		{
			dx = klabs(player[pyrn].x-SampleRay[wIndex].x);
			dy = klabs(player[pyrn].y-SampleRay[wIndex].y);
			sqrdist = ksqrt(dx*dx+dy*dy) >> 6;

			wPan = 2048 + player[pyrn].ang - getangle(player[pyrn].x-SampleRay[wIndex].x,player[pyrn].y-SampleRay[wIndex].y);
			wPan = (wPan & 2047) >> 6;

			FX_Pan3D(SampleRay[wIndex].handle, wPan, sqrdist);
		}
}

// Location Stuff End

/*
Brutal in-place transformation of a SOS HMP file (a.k.a. NDMF according to sosm.h)
into Standard MIDI, mutating global looping controllers into Apogee EMIDI equivalents.

By Jonathon Fowler, 2023
Provided to the public domain given how dubiously licensed the sources of information
going into this were. Realised through a combination of:
  - SOS.H in the Witchaven code dump exposing the file structure
  - http://www.r-t-c-m.com/knowledge-base/downloads-rtcm/tekwar-tools/sos40.zip
    providing the SOS special MIDI controller descriptions
  - A crucial hint about variable length encoding byte order at
    https://github.com/Mindwerks/wildmidi/blob/master/docs/formats/HmpFileFormat.txt#L84-L96

Overall:
    struct ndmfheader header;
    struct ndmftracks tracks[header.numtracks];
    uint8_t branchtable[];

    NDMF is little-endian, MIDI is big-endian.
    NDMF variable-length encoding: 0aaaaaaa 0bbbbbbb 1ccccccc
    MIDI variable-length encoding: 1ccccccc 1bbbbbbb 0aaaaaaa

Transformation can happen in-place because NDMF has a massive header compared to MIDI,
so every write will be happening onto ground already trodden. Strict aliasing be damned.
*/

#if defined(__GNUC__) || defined(__clang__)
#define PACKED_STRUCT struct __attribute__ ((packed))
#elif defined(_MSC_VER)
#define PACKED_STRUCT struct
#pragma pack(1)
#else
#define PACKED_STRUCT struct
#endif

PACKED_STRUCT ndmfheader {
     uint8_t ident[32];       // "HMIMIDIP013195" \0...
     uint32_t branchofs;      // File offset to the branch table at the end
     uint32_t pad[3];
     uint32_t numtracks;
     uint32_t ticksperqunote;
     uint32_t tempo;          // Game clock dependent
     uint32_t playtime;       // Song length in seconds
     uint32_t channelprio[16];
     uint32_t trackmap[32][5];
     uint8_t  ctrlrestore[128];
     uint32_t pad2[2];
};

PACKED_STRUCT ndmftrackheader {
     uint32_t tracknum;
     uint32_t tracklen;       // Header length inclusive
     uint32_t channel;
     uint8_t data[];          // [tracklen-12]
};

PACKED_STRUCT smfheader {
     uint8_t ident[4];        // "MThd"
     uint32_t headsize;       // 6
     uint16_t format;
     uint16_t numtracks;
     uint16_t ticksperqunote;
};
PACKED_STRUCT smftrackheader {
     uint8_t ident[4];        // "MTrk"
     uint32_t tracklen;       // Header length exclusive
     uint8_t data[];          // [tracklen]
};

static int transmutehmp(char *filedata)
{
     const char ndmfident[] = "HMIMIDIP013195";
     const int commandlengths[8] = { 2, 2, 2, 2, 1, 1, 2, -1 };
     const int syscomlengths[16] =  { -1, 0, 2, 1, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, -1 };

     if (memcmp(ndmfident, filedata, sizeof ndmfident)) return -1;

     // Extract the important values from the NDMF header.
     struct ndmfheader *ndmfhead = (struct ndmfheader *)filedata;
     int numtracks = B_LITTLE32(ndmfhead->numtracks);
     int ticksperqunote = B_LITTLE32(ndmfhead->ticksperqunote);
     int tempo = 120000000 / B_LITTLE32(ndmfhead->tempo);
     ndmfhead = NULL;

     // Construct a new MIDI header.
     struct smfheader *smfhead = (struct smfheader *)filedata;
     memcpy(smfhead->ident, "MThd", 4);
     smfhead->headsize = B_BIG32(6);
     smfhead->format = B_BIG16(1);
     smfhead->numtracks = B_BIG16(numtracks);
     smfhead->ticksperqunote = B_BIG16(ticksperqunote);

     // Transcribe tracks.
     int ndmffileofs = sizeof(struct ndmfheader);
     int smffileofs = sizeof(struct smfheader);
     for (int trk = 0; trk < numtracks; trk++) {
          struct ndmftrackheader *ndmftrack = (struct ndmftrackheader *)&filedata[ndmffileofs];
          struct smftrackheader *smftrack = (struct smftrackheader *)&filedata[smffileofs];

          int ndmfdatalen = B_LITTLE32(ndmftrack->tracklen) - 12;
          int smfdatalen = ndmfdatalen;
          if (trk == 0) {
               // We need to add a tempo event to the first MIDI track.
               smfdatalen += 7;
          }

          memcpy(smftrack->ident, "MTrk", 4);
          smftrack->tracklen = B_BIG32(smfdatalen);

          uint8_t *ndmfdata = (uint8_t *)&ndmftrack->data[0];
          uint8_t *smfdata = (uint8_t *)&smftrack->data[0];

          if (trk == 0) {
               // Insert a tempo event.
               *(smfdata++) = 0;
               *(smfdata++) = 0xff;
               *(smfdata++) = 0x51;
               *(smfdata++) = 3;
               *(smfdata++) = (tempo>>16)&0xff;
               *(smfdata++) = (tempo>>8)&0xff;
               *(smfdata++) = tempo&0xff;
          }

          // Process events.
          uint8_t status = 0;
          for (int i = 0; i < ndmfdatalen; ) {
               uint8_t b;
               int copylen = 0;

               // Re-encode the offset.
               uint8_t vlenbytes[4], vlencnt = 0;
               do {
                    b = ndmfdata[i++];
                    vlenbytes[vlencnt++] = b & 0x7f;
               } while (!(b & 0x80));
               do {
                    b = vlenbytes[--vlencnt];
                    if (vlencnt) b |= 0x80;
                    *(smfdata++) = b;
               } while (vlencnt > 0);

               b = ndmfdata[i];
               if (b&0x80) {
                    // A new status byte.
                    *(smfdata++) = b;
                    i++;

                    status = b;    // Keep for running status.
                    copylen = commandlengths[(status & 0x7f)>>4];

                    if ((b&0xf0) == 0xf0) {
                         switch (b&0x0f) {
                              case 0x0: // Sysex.
                                   do *(smfdata++) = (b = ndmfdata[i++]);
                                   while (!(b&0x80) && b != 0xf7);
                                   break;
                              case 0xf: // Meta.
                                   *(smfdata++) = ndmfdata[i++];  // Type.
                                   copylen = (*(smfdata++) = ndmfdata[i++]);     // Length.
                                   break;
                              default:  // Sys common.
                                   copylen = syscomlengths[b&0x0f];
                                   break;
                         }
                    } else if ((b&0xf0) == 0xb0) {     // Controller change.
                         // SOS/EMIDI custom controller range. For whatever reason SOS
                         // controller values have their high bit set.
                         if (ndmfdata[i] >= 102 && ndmfdata[i] <= 119) {
                              if (trk == 1 && ndmfdata[i] == 110) {        // Global loop start
                                   *(smfdata++) = 118;
                                   *(smfdata++) = (ndmfdata[i+1] & 0x7f);
                              } else if (trk == 1 && ndmfdata[i] == 111) { // Global loop end.
                                   *(smfdata++) = 119;
                                   *(smfdata++) = 127;
                              } else {
                                   *(smfdata++) = 102; // Neuter all other controllers.
                                   *(smfdata++) = 0;
                              }
                              i += 2;
                              copylen = 0;
                         }
                    }
               } else {
                    copylen = commandlengths[(status & 0x7f)>>4];
               }

               for (; copylen>0; copylen--) {     // Copy data bytes.
                    *(smfdata++) = ndmfdata[i++];
               }
          }

          ndmffileofs += ndmfdatalen + 12;
          smffileofs += smfdatalen + 8;
     }

     return smffileofs;
}

#undef PACKED_STRUCT
#ifdef _MSC_VER
#pragma pack()
#endif
