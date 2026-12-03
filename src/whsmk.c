#define  GAME
#include <ctype.h>
#include "icorp.h"
#include "fx_man.h"
#include "smacker.h"

static smk smkseq;
#define NUMSMKTILES 3
#define SMKPICNUM0 (MAXTILES-NUMSMKTILES)

#define SMKAUDIOBUFSZ (32768)
static char smkaudiobuf[SMKAUDIOBUFSZ];
static unsigned long smkaudiowrite = 0, smkaudioread = 0;

static void smkplayfeeder(char **ptr, unsigned int *length) {
     *ptr = &smkaudiobuf[smkaudioread];
     *length = 2048;
     smkaudioread = (smkaudioread + 2048) % SMKAUDIOBUFSZ;
}

char *levelname[16] = {
     "antechamber of asmodeus",
     "halls of ragnoth",
     "lokis tomb",
     "forsaken realm",
     "eye of midian",
     "dungeon of disembowlment",
     "stronghold of chaos",
     "jaws of venom",
     "descent into doom",
     "hack n sniff",
     "straits of perdition",
     "plateau of insanity",
     "crypt of decay",
     "mausoleum of madness",
     "gateway into oblivion",
     "lungs of hell"
};

extern int treasurescnt, treasuresfound, killcnt, kills, expgained, mapon;

// Draws text into a 320x200 row-major frame buffer using the tile font.
static void
texttobuf(unsigned char *buffer, int x, int y, short fontstart, const char *text, int bufw, int bufh)
{
     int offset = 0, i, sl = (int)strlen(text);

     for (i = 0; i < sl; i++) {
          int letter, xl, yl, termxl, termyl;
          unsigned char ltr = (unsigned char)toupper((unsigned char)text[i]);
          const unsigned char *pic;

          if (x + offset > bufw) break;
          if (ltr == ' ') { offset += 6; continue; }
          if (ltr >= 'A' && ltr <= 'Z') letter = ltr - 'A';
          else if (ltr >= '0' && ltr <= '9') letter = ltr - '0' + 26;
          else letter = 0;
          letter += fontstart;
          if (waloff[letter] == 0) loadtile(letter);
          termxl = tilesizx[letter];
          termyl = tilesizy[letter];
          pic = (const unsigned char *)waloff[letter];
          if (!pic) continue;
          for (yl = 0; yl < termyl && y + yl < bufh; yl++) {
               for (xl = 0; xl < termxl && x + offset + xl < bufw; xl++) {
                    unsigned char c = pic[xl * termyl + yl];
                    if (c != 255) buffer[(y + yl) * bufw + x + offset + xl] = c;
               }
          }
          offset += termxl;
     }
}

static int smkbonus;

static void
smkstatsoverlay(unsigned char *frame, int w, int h)
{
     static const char *ratings[] = { "poor", "average", "good", "perfect" };
     char buf[64];
     int rating = 0, killp, treap;

     killp = (kills * 100) / (killcnt + 1);
     treap = (treasuresfound * 100) / (treasurescnt + 1);
     rating = (killp + treap) / 2;
     rating = rating >= 95 ? 3 : rating >= 70 ? 2 : rating >= 40 ? 1 : 0;
     (void)smkbonus;


     texttobuf(frame, 10, 13, THEFONT, levelname[mapon & 15], w, h);
     texttobuf(frame, 10, 31, THEFONT, "level conquered", w, h);
     texttobuf(frame, 10, 64, THEFONT, "enemies killed", w, h);
     sprintf(buf, "%d of %d", kills, killcnt);
     texttobuf(frame, 160 + 48 + 14, 64, THEFONT, buf, w, h);
     texttobuf(frame, 10, 64 + 18, THEFONT, "treasures found", w, h);
     sprintf(buf, "%d of %d", treasuresfound, treasurescnt);
     texttobuf(frame, 160 + 48 + 14, 64 + 18, THEFONT, buf, w, h);
     texttobuf(frame, 10, 64 + 18 * 2, THEFONT, "experience gained", w, h);
     sprintf(buf, "%d", expgained + smkbonus);
     texttobuf(frame, 160 + 48 + 14, 64 + 18 * 2, THEFONT, buf, w, h);
     texttobuf(frame, 10, 64 + 18 * 3, THEFONT, "rating", w, h);
     texttobuf(frame, 160 + 48 + 14, 64 + 18 * 3, THEFONT, ratings[rating], w, h);
     texttobuf(frame, 10, 64 + 18 * 4, THEFONT, "bonus", w, h);
     sprintf(buf, "%d", smkbonus);
     texttobuf(frame, 160 + 48 + 14, 64 + 18 * 4, THEFONT, buf, w, h);
}

// s: 0 = intro, 1/3/4 = endings, 2 = level-complete statistics
int
smkplayseq(int s)
{
     static const char *smklist[] = { "intro", "ending1", "stairs", "ending2", "ending3" };
     const char *name = smklist[(s >= 0 && s < 5) ? s : 0];
     char path[BMAX_PATH]; signed char result = SMK_DONE;
     int fh, flen, i, ret = 0;

     unsigned char smkpal[NUMSMKTILES][768], smkchannels[7], smkbitdepth[7], *smkbuf = NULL;
     unsigned char *smkframes = NULL;
     unsigned long smkx, smky, smkaudrate[7];

     unsigned long playframe, decodeframe;
     double usf, clocktime, nowtime;
     int voice = -1, frame;

     snprintf(path, sizeof(path), "smk/%s.smk", name);
     if (s == 2) {
          int killp, treap, rating;
          if (kills > killcnt) kills = killcnt;
          if (treasuresfound > treasurescnt) treasuresfound = treasurescnt;
          killp = (kills * 100) / (killcnt + 1);
          treap = (treasuresfound * 100) / (treasurescnt + 1);
          rating = (killp + treap) / 2;
          rating = rating >= 95 ? 3 : rating >= 70 ? 2 : rating >= 40 ? 1 : 0;
          smkbonus = rating * 500;
          player[0].score += smkbonus;
     }
     if ((fh = kopen4load(path, 0)) < 0) {
          snprintf(path, sizeof(path), "%s.smk", name);
          fh = kopen4load(path, 0);
     }
     if (fh < 0) {
          debugprintf("smkplayseq(\"%s\") failed\n", name);
          return -1;
     }

     flen = kfilelength(fh);
     smkbuf = (unsigned char *)malloc(flen);
     if (smkbuf == NULL) {
          kclose(fh);
          debugprintf("smkplayseq(\"%s\") malloc of %d bytes failed\n", name, flen);
          return -1;
     }

     if (kread(fh, smkbuf, flen) != flen) {
          buildprintf("smkplayseq(\"%s\"): short read of %d byte file\n", name, flen);
          kclose(fh);
          free(smkbuf);
          return -1;
     }
     kclose(fh);
     buildprintf("smkplayseq(\"%s\"): loaded %d bytes\n", path, flen);

     // libsmacker asserts on malformed input, so sanity-check the header first.
     {
          const unsigned char *h = smkbuf;
          unsigned long frames = 0, trees = 0;
          int ok = flen >= 104 && h[0] == 'S' && h[1] == 'M' && h[2] == 'K' && (h[3] == '2' || h[3] == '4');
          if (ok) {
               frames = h[12] | (h[13] << 8) | (h[14] << 16) | ((unsigned long)h[15] << 24);
               trees = h[52] | (h[53] << 8) | (h[54] << 16) | ((unsigned long)h[55] << 24);
               if (frames > 100000 || 104 + frames * 5 + trees > (unsigned long)flen) ok = 0;
          }
          if (!ok) {
               buildprintf("smkplayseq(\"%s\"): not a valid Smacker file; skipping\n", path);
               free(smkbuf);
               return -1;
          }
     }

     smkseq = smk_open_memory(smkbuf, flen);
     if (!smkseq) {
          free(smkbuf);
          debugprintf("smk_open_memory() returned null\n");
          return -1;
     }

     smk_enable_all(smkseq, SMK_VIDEO_TRACK | SMK_AUDIO_TRACK_0);
     smk_info_all(smkseq, NULL, NULL, &usf);
     smk_info_video(smkseq, &smkx, &smky, NULL);
     smk_info_audio(smkseq, NULL, smkchannels, smkbitdepth, smkaudrate);
     if (smkbitdepth[0] != 8 || smkchannels[0] > 2) {
          debugprintf("smkplayseq(\"%s\") is not 8-bit mono/stereo audio\n", name);
          ret = -1;
          goto end;
     }

     // Smacker frames are decoded linewise, but BUILD expects its
     // tiles columnwise, so we will treat the tile as though it's
     // rotated 90 degrees and flipped horizontally.

     smkframes = malloc(NUMSMKTILES * smkx*smky);
     if (!smkframes) {
          debugprintf("smkplayseq(\"%s\") malloc of frames failed\n", name);
          ret = -1;
          goto end;
     }
     for (i = 0; i < NUMSMKTILES; i++) {
          tilesizx[SMKPICNUM0+i] = smky;
          tilesizy[SMKPICNUM0+i] = smkx;
          waloff[SMKPICNUM0+i] = (intptr_t)&smkframes[i*smkx*smky];
     }

     smkaudiowrite = smkaudioread = 0;
     decodeframe = playframe = 0;
     result = smk_first(smkseq);

     while (result == SMK_MORE || (playframe < decodeframe && result == SMK_LAST)) {
          while (decodeframe - playframe < NUMSMKTILES && result == SMK_MORE) {
               unsigned long audiolen, slice, downsamp;
               const unsigned char *audiodata, *palptr;

               frame = decodeframe % NUMSMKTILES;
               memcpy(&smkframes[frame*smkx*smky], smk_get_video(smkseq), smkx*smky);
               if (s == 2) smkstatsoverlay(&smkframes[frame*smkx*smky], (int)smkx, (int)smky);
               for (palptr = smk_get_palette(smkseq), i=256*3-1; i>=0; i--)
                   smkpal[frame][i] = palptr[i] >> 2;

               audiolen = smk_get_audio_size(smkseq, 0);
               audiodata = smk_get_audio(smkseq, 0);
               if (smkchannels[0] == 2) audiolen >>= 1;     // Stereo is downmixed for JFAudiolib.
               while (audiolen > 0) {
                    if (smkaudiowrite + audiolen > SMKAUDIOBUFSZ) {
                         slice = SMKAUDIOBUFSZ - smkaudiowrite;
                    } else {
                         slice = audiolen;
                    }
                    if (smkchannels[0] == 2) {
                         downsamp = slice - 1;
                         do { smkaudiobuf[smkaudiowrite+downsamp] =
                              (audiodata[(downsamp<<1)+0] >> 1) +
                              (audiodata[(downsamp<<1)+1] >> 1);
                         } while (downsamp--);
                    } else {
                         memcpy(&smkaudiobuf[smkaudiowrite], audiodata, slice);
                    }
                    audiodata += slice * smkchannels[0];
                    audiolen -= slice;
                    smkaudiowrite = (smkaudiowrite + slice) % SMKAUDIOBUFSZ;
               }

               decodeframe++;
               result = smk_next(smkseq);
               if (result == SMK_ERROR) {
                    ret = -1;
                    goto end;
               }
          }

          nowtime = (double)getusecticks();

          if (voice < 0) {
               voice = FX_StartDemandFeedPlayback(smkplayfeeder, (int)smkaudrate[0],
                    0, 63, 63, 63, 1, (unsigned int)-1);
               if (voice < 0) {
                    debugprintf("smkplayseq(\"%s\") failed to start audio playback\n", name);
                    ret = -1;
                    goto end;
               }

               clocktime = nowtime;
          }

          while (nowtime - clocktime >= usf) clocktime += usf, playframe++;
          frame = playframe % NUMSMKTILES;

          setbrightness(-1, smkpal[frame], 2|4);
#if USE_POLYMOST && USE_OPENGL
          invalidatetile(SMKPICNUM0+frame, 0, -1);
#endif
          clearallviews(0);
          rotatesprite(160<<16, 100<<16, divscale16(200, tilesizx[SMKPICNUM0+frame]),
                      512, SMKPICNUM0+frame, 0, 0, 2+4+64, 0, 0, xdim-1, ydim-1);
          nextpage();

          handleevents();
          if (keystatus[0x1]|keystatus[0x1c]|keystatus[0x39]|keystatus[0x9c]) {
               keystatus[0x1]=keystatus[0x1c]=keystatus[0x39]=keystatus[0x9c]=0;
               ret = 1;
               break;
          }
          if (!FX_SoundActive(voice)) { // If the audio stops for some reason.
               break;
          }
     }

end:
     if (result == SMK_ERROR) debugprintf("smkplayseq(\"%s\") error at decodeframe %lud (%d)\n", name, decodeframe, result);
     if (voice >= 0) FX_StopSound(voice);
     if (smkseq) smk_close(smkseq);
     smkseq = NULL;
     if (smkbuf) free(smkbuf);

     for (i = 0; i < NUMSMKTILES; i++) waloff[SMKPICNUM0+i] = 0;
     if (smkframes) free(smkframes);

     return ret;
}
