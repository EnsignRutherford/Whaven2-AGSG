// Atari GameStation Go support for the SDL2 interface layer.
//
// Included by sdlayer2.c when built with WHAVEN_GAMESTATION_GO. Provides:
//  - a direct DRM dumb-buffer presenter (the device's KMSDRM window-surface
//    path is slow and unstable), with a hardware-scaled overlay plane;
//  - direct evdev readers for the numeric keypad and the trackball;
//  - filters for the phantom inputs the OS generates for the volume keys.
//
// No libdrm dependency: the few ioctls used are stable kernel UAPI.

#include <SDL_syswm.h>
#include <fcntl.h>
#include <unistd.h>
#include <poll.h>
#include <errno.h>
#include <stdint.h>
#include <sys/ioctl.h>
#include <sys/mman.h>
#include <linux/input.h>

static int gsg_input_debug;

// ---- DRM ioctl structures --------------------------------------------------

struct gsg_drm_modeinfo {
	uint32_t clock;
	uint16_t hdisplay, hsync_start, hsync_end, htotal, hskew;
	uint16_t vdisplay, vsync_start, vsync_end, vtotal, vscan;
	uint32_t vrefresh;
	uint32_t flags;
	uint32_t type;
	char name[32];
};

struct gsg_drm_card_res {
	uint64_t fb_id_ptr, crtc_id_ptr, connector_id_ptr, encoder_id_ptr;
	uint32_t count_fbs, count_crtcs, count_connectors, count_encoders;
	uint32_t min_width, max_width, min_height, max_height;
};

struct gsg_drm_crtc {
	uint64_t set_connectors_ptr;
	uint32_t count_connectors;
	uint32_t crtc_id;
	uint32_t fb_id;
	uint32_t x, y;
	uint32_t gamma_size;
	uint32_t mode_valid;
	struct gsg_drm_modeinfo mode;
};

struct gsg_drm_encoder {
	uint32_t encoder_id, encoder_type, crtc_id, possible_crtcs, possible_clones;
};

struct gsg_drm_connector {
	uint64_t encoders_ptr, modes_ptr, props_ptr, prop_values_ptr;
	uint32_t count_modes, count_props, count_encoders;
	uint32_t encoder_id, connector_id;
	uint32_t connector_type, connector_type_id;
	uint32_t connection;
	uint32_t mm_width, mm_height, subpixel, pad;
};

struct gsg_drm_fb_cmd { uint32_t fb_id, width, height, pitch, bpp, depth, handle; };
struct gsg_drm_page_flip { uint32_t crtc_id, fb_id, flags, reserved; uint64_t user_data; };
struct gsg_drm_create_dumb { uint32_t height, width, bpp, flags; uint32_t handle, pitch; uint64_t size; };
struct gsg_drm_map_dumb { uint32_t handle, pad; uint64_t offset; };
struct gsg_drm_destroy_dumb { uint32_t handle; };
struct gsg_drm_event { uint32_t type, length; };
struct gsg_drm_client_cap { uint64_t capability, value; };
struct gsg_drm_plane_res { uint64_t plane_id_ptr; uint32_t count_planes; };
struct gsg_drm_get_plane {
	uint32_t plane_id, crtc_id, fb_id;
	uint32_t possible_crtcs, gamma_size, count_format_types;
	uint64_t format_type_ptr;
};
struct gsg_drm_set_plane {
	uint32_t plane_id, crtc_id, fb_id, flags;
	int32_t crtc_x, crtc_y;
	uint32_t crtc_w, crtc_h;
	uint32_t src_x, src_y, src_h, src_w; // 16.16 fixed point; h before w (UAPI)
};
struct gsg_drm_wait_vblank { int32_t type; uint32_t sequence; int32_t tval_sec; int32_t tval_usec; };

#define GSG_DRM_IOWR(nr, t) _IOWR('d', nr, t)
#define GSG_DRM_IOCTL_GETRESOURCES GSG_DRM_IOWR(0xA0, struct gsg_drm_card_res)
#define GSG_DRM_IOCTL_GETCRTC      GSG_DRM_IOWR(0xA1, struct gsg_drm_crtc)
#define GSG_DRM_IOCTL_SETCRTC      GSG_DRM_IOWR(0xA2, struct gsg_drm_crtc)
#define GSG_DRM_IOCTL_GETENCODER   GSG_DRM_IOWR(0xA6, struct gsg_drm_encoder)
#define GSG_DRM_IOCTL_GETCONNECTOR GSG_DRM_IOWR(0xA7, struct gsg_drm_connector)
#define GSG_DRM_IOCTL_ADDFB        GSG_DRM_IOWR(0xAE, struct gsg_drm_fb_cmd)
#define GSG_DRM_IOCTL_RMFB         GSG_DRM_IOWR(0xAF, uint32_t)
#define GSG_DRM_IOCTL_PAGE_FLIP    GSG_DRM_IOWR(0xB0, struct gsg_drm_page_flip)
#define GSG_DRM_IOCTL_CREATE_DUMB  GSG_DRM_IOWR(0xB2, struct gsg_drm_create_dumb)
#define GSG_DRM_IOCTL_MAP_DUMB     GSG_DRM_IOWR(0xB3, struct gsg_drm_map_dumb)
#define GSG_DRM_IOCTL_DESTROY_DUMB GSG_DRM_IOWR(0xB4, struct gsg_drm_destroy_dumb)
#define GSG_DRM_IOCTL_SET_CLIENT_CAP _IOW('d', 0x0d, struct gsg_drm_client_cap)
#define GSG_DRM_IOCTL_GETPLANERES  GSG_DRM_IOWR(0xB5, struct gsg_drm_plane_res)
#define GSG_DRM_IOCTL_GETPLANE     GSG_DRM_IOWR(0xB6, struct gsg_drm_get_plane)
#define GSG_DRM_IOCTL_SETPLANE     GSG_DRM_IOWR(0xB7, struct gsg_drm_set_plane)
#define GSG_DRM_IOCTL_WAIT_VBLANK  GSG_DRM_IOWR(0x3a, struct gsg_drm_wait_vblank)

#define GSG_DRM_EVENT_FLIP_COMPLETE 0x02
#define GSG_DRM_PAGE_FLIP_EVENT     0x01
#define GSG_DRM_MODE_CONNECTED      1
#define GSG_DRM_MODE_TYPE_PREFERRED 8
#define GSG_DRM_CLIENT_CAP_UNIVERSAL_PLANES 2
#define GSG_DRM_FORMAT_RGB565       0x36314752 // fourcc('R','G','1','6')

struct gsg_drm_buf {
	uint32_t handle, fb_id, pitch;
	uint64_t size;
	void *map;
};

static int gsg_drm_fd = -1; // borrowed from SDL, never closed by us
static uint32_t gsg_drm_crtc_id, gsg_drm_connector_id, gsg_drm_crtc_index;
static struct gsg_drm_modeinfo gsg_drm_mode;
static struct gsg_drm_crtc gsg_drm_saved_crtc;
static struct gsg_drm_buf gsg_drm_bufs[2];
static int gsg_drm_back = 1;
static int gsg_drm_flip_pending;
static int gsg_drm_active;
static int gsg_drm_failed;      // permanently unavailable; use the SDL renderer

// Hardware-scaled overlay plane showing the engine frame at its own size.
static uint32_t gsg_drm_overlay_plane;
static struct gsg_drm_buf gsg_drm_overlay_bufs[2];
static int gsg_drm_overlay_back;
static int gsg_drm_overlay_w, gsg_drm_overlay_h;
static int gsg_drm_overlay_active, gsg_drm_overlay_failed;

// Destination rectangle on the panel (aspect-preserving, centred).
static int gsg_dst_x, gsg_dst_y, gsg_dst_w, gsg_dst_h;

// CPU-scaled fallback tables.
static int *gsg_xmap, *gsg_ymap;
static uint16_t *gsg_linebuf;
static int gsg_map_w, gsg_map_h, gsg_map_dw, gsg_map_dh, gsg_clear_pending;

static void gsg_buf_free(struct gsg_drm_buf *b)
{
	if (b->fb_id) ioctl(gsg_drm_fd, GSG_DRM_IOCTL_RMFB, &b->fb_id);
	if (b->map) munmap(b->map, b->size);
	if (b->handle) {
		struct gsg_drm_destroy_dumb d = { b->handle };
		ioctl(gsg_drm_fd, GSG_DRM_IOCTL_DESTROY_DUMB, &d);
	}
	memset(b, 0, sizeof(*b));
}

// Creates a zero-filled RGB565 dumb buffer.
static int gsg_buf_create(struct gsg_drm_buf *b, int w, int h)
{
	struct gsg_drm_create_dumb c = { (uint32_t)h, (uint32_t)w, 16, 0, 0, 0, 0 };
	struct gsg_drm_fb_cmd fb;
	struct gsg_drm_map_dumb map;

	memset(b, 0, sizeof(*b));
	if (ioctl(gsg_drm_fd, GSG_DRM_IOCTL_CREATE_DUMB, &c) < 0) return -1;
	b->handle = c.handle;
	b->pitch = c.pitch;
	b->size = c.size;

	fb = (struct gsg_drm_fb_cmd){ 0, (uint32_t)w, (uint32_t)h, b->pitch, 16, 16, b->handle };
	if (ioctl(gsg_drm_fd, GSG_DRM_IOCTL_ADDFB, &fb) < 0) goto fail;
	b->fb_id = fb.fb_id;

	map = (struct gsg_drm_map_dumb){ b->handle, 0, 0 };
	if (ioctl(gsg_drm_fd, GSG_DRM_IOCTL_MAP_DUMB, &map) < 0) goto fail;

	b->map = mmap(NULL, b->size, PROT_READ | PROT_WRITE, MAP_SHARED, gsg_drm_fd, (off_t)map.offset);
	if (b->map == MAP_FAILED) {
		b->map = NULL;
		goto fail;
	}
	memset(b->map, 0, b->size);
	return 0;

fail:
	gsg_buf_free(b);
	return -1;
}

static void gsg_drm_wait_flip(void)
{
	struct pollfd pfd;

	if (!gsg_drm_flip_pending) return;

	pfd.fd = gsg_drm_fd; pfd.events = POLLIN; pfd.revents = 0;
	if (poll(&pfd, 1, 100) > 0) {
		char evbuf[256];
		ssize_t n = read(gsg_drm_fd, evbuf, sizeof(evbuf));
		ssize_t off = 0;
		while (n > 0 && off + (ssize_t)sizeof(struct gsg_drm_event) <= n) {
			const struct gsg_drm_event *ev = (const struct gsg_drm_event *)(evbuf + off);
			if (ev->type == GSG_DRM_EVENT_FLIP_COMPLETE) gsg_drm_flip_pending = 0;
			if (ev->length < sizeof(struct gsg_drm_event)) break;
			off += ev->length;
		}
	}
	gsg_drm_flip_pending = 0;
}

static void gsg_drm_overlay_teardown(void)
{
	int i;

	if (gsg_drm_overlay_plane) {
		struct gsg_drm_set_plane set;
		memset(&set, 0, sizeof(set));
		set.plane_id = gsg_drm_overlay_plane;
		set.crtc_id = gsg_drm_crtc_id;
		ioctl(gsg_drm_fd, GSG_DRM_IOCTL_SETPLANE, &set); // fb_id 0 disables it
	}
	for (i = 0; i < 2; i++) gsg_buf_free(&gsg_drm_overlay_bufs[i]);
	gsg_drm_overlay_plane = 0;
	gsg_drm_overlay_active = 0;
	gsg_drm_overlay_w = gsg_drm_overlay_h = 0;
}

static void gsg_drm_shutdown(void)
{
	int i;

	free(gsg_xmap); gsg_xmap = NULL;
	free(gsg_ymap); gsg_ymap = NULL;
	free(gsg_linebuf); gsg_linebuf = NULL;
	gsg_map_w = gsg_map_h = 0;

	if (!gsg_drm_active) return;

	gsg_drm_wait_flip();
	gsg_drm_overlay_teardown();
	gsg_drm_overlay_failed = 0;

	// Restore the CRTC as it was before we took it over.
	if (gsg_drm_saved_crtc.mode_valid) {
		struct gsg_drm_crtc restore = gsg_drm_saved_crtc;
		restore.set_connectors_ptr = (uintptr_t)&gsg_drm_connector_id;
		restore.count_connectors = 1;
		ioctl(gsg_drm_fd, GSG_DRM_IOCTL_SETCRTC, &restore);
	}
	for (i = 0; i < 2; i++) gsg_buf_free(&gsg_drm_bufs[i]);

	gsg_drm_active = 0;
	gsg_drm_flip_pending = 0;
	gsg_drm_fd = -1;
}

// Finds the connected connector whose preferred mode is exactly w x h, sets
// the CRTC to a pair of black dumb buffers and takes over presentation.
// Returns nonzero on success; on failure gsg_drm_failed is set.
static int gsg_drm_setup(SDL_Window *win)
{
	SDL_SysWMinfo wminfo;
	struct gsg_drm_card_res res;
	uint32_t *crtcs = NULL, *connectors = NULL;
	uint32_t i, foundConnector = 0, foundCrtc = 0;
	int foundScore = -1;
	struct gsg_drm_modeinfo foundMode;
	struct gsg_drm_crtc saved, set;
	int w = 0, h = 0, k;

	gsg_drm_active = 0;
	memset(&foundMode, 0, sizeof(foundMode));

	SDL_GetWindowSize(win, &w, &h);

	SDL_VERSION(&wminfo.version);
	if (!SDL_GetWindowWMInfo(win, &wminfo) || wminfo.subsystem != SDL_SYSWM_KMSDRM) {
		buildputs("GameStation: direct DRM unavailable (not a KMSDRM window).\n");
		gsg_drm_failed = 1;
		return 0;
	}
	gsg_drm_fd = wminfo.info.kmsdrm.drm_fd;

	memset(&res, 0, sizeof(res));
	if (ioctl(gsg_drm_fd, GSG_DRM_IOCTL_GETRESOURCES, &res) < 0 || !res.count_connectors || !res.count_crtcs) {
		buildprintf("GameStation: DRM GETRESOURCES failed: %s\n", strerror(errno));
		goto nodrm;
	}

	crtcs = (uint32_t *)calloc(res.count_crtcs, sizeof(uint32_t));
	connectors = (uint32_t *)calloc(res.count_connectors, sizeof(uint32_t));
	if (!crtcs || !connectors) goto nodrm;
	res.crtc_id_ptr = (uintptr_t)crtcs;
	res.connector_id_ptr = (uintptr_t)connectors;
	// Leftover counts with null pointers make the kernel write to address 0.
	res.count_fbs = 0;
	res.count_encoders = 0;
	if (ioctl(gsg_drm_fd, GSG_DRM_IOCTL_GETRESOURCES, &res) < 0) {
		buildprintf("GameStation: DRM GETRESOURCES fetch failed: %s\n", strerror(errno));
		goto nodrm;
	}

	for (i = 0; i < res.count_connectors; i++) {
		struct gsg_drm_connector conn;
		struct gsg_drm_modeinfo *modes, connMode;
		uint32_t *encoders, encoderIds[8], numEncoders = 0, connCrtc = 0, m, e, c;
		int score;

		memset(&conn, 0, sizeof(conn));
		conn.connector_id = connectors[i];
		if (ioctl(gsg_drm_fd, GSG_DRM_IOCTL_GETCONNECTOR, &conn) < 0) continue;
		if (conn.connection != GSG_DRM_MODE_CONNECTED || conn.count_modes == 0) continue;

		modes = (struct gsg_drm_modeinfo *)calloc(conn.count_modes, sizeof(*modes));
		encoders = (uint32_t *)calloc(conn.count_encoders ? conn.count_encoders : 1, sizeof(uint32_t));
		if (!modes || !encoders) { free(modes); free(encoders); continue; }
		conn.modes_ptr = (uintptr_t)modes;
		conn.encoders_ptr = (uintptr_t)encoders;
		conn.count_props = 0; // don't request properties
		if (ioctl(gsg_drm_fd, GSG_DRM_IOCTL_GETCONNECTOR, &conn) < 0) {
			free(modes); free(encoders);
			continue;
		}

		connMode = modes[0];
		for (m = 0; m < conn.count_modes; m++) {
			if (modes[m].type & GSG_DRM_MODE_TYPE_PREFERRED) {
				connMode = modes[m];
				break;
			}
		}

		if (conn.encoder_id) encoderIds[numEncoders++] = conn.encoder_id;
		for (e = 0; e < conn.count_encoders && numEncoders < 8; e++) encoderIds[numEncoders++] = encoders[e];

		for (e = 0; e < numEncoders && !connCrtc; e++) {
			struct gsg_drm_encoder enc;
			memset(&enc, 0, sizeof(enc));
			enc.encoder_id = encoderIds[e];
			if (ioctl(gsg_drm_fd, GSG_DRM_IOCTL_GETENCODER, &enc) < 0) continue;
			if (enc.crtc_id) {
				connCrtc = enc.crtc_id;
			} else {
				for (c = 0; c < res.count_crtcs; c++) {
					if (enc.possible_crtcs & (1u << c)) { connCrtc = crtcs[c]; break; }
				}
			}
		}
		free(modes); free(encoders);
		if (!connCrtc) continue;

		// A connected dock display (DisplayPort / HDMI-A) wins, then a connector
		// whose mode matches the window, then the first connected one. The frame
		// is scaled to the connector's native mode when presenting.
		score = (conn.connector_type == 10 || conn.connector_type == 11) ? 2 :
			(connMode.hdisplay == (uint16_t)w && connMode.vdisplay == (uint16_t)h) ? 1 : 0;
		if (score > foundScore) {
			foundScore = score;
			foundConnector = conn.connector_id;
			foundCrtc = connCrtc;
			foundMode = connMode;
		}
	}

	if (!foundConnector) {
		buildprintf("GameStation: direct DRM found no connected connector; using SDL renderer.\n");
		goto nodrm;
	}
	if (foundMode.hdisplay != (uint16_t)w || foundMode.vdisplay != (uint16_t)h)
		buildprintf("GameStation: direct DRM using connector's native %ux%u for window %dx%d.\n",
			foundMode.hdisplay, foundMode.vdisplay, w, h);

	gsg_drm_crtc_index = 0;
	for (i = 0; i < res.count_crtcs; i++) {
		if (crtcs[i] == foundCrtc) { gsg_drm_crtc_index = i; break; }
	}
	free(crtcs); crtcs = NULL;
	free(connectors); connectors = NULL;

	gsg_drm_crtc_id = foundCrtc;
	gsg_drm_connector_id = foundConnector;
	gsg_drm_mode = foundMode;

	memset(&saved, 0, sizeof(saved));
	saved.crtc_id = gsg_drm_crtc_id;
	if (ioctl(gsg_drm_fd, GSG_DRM_IOCTL_GETCRTC, &saved) == 0) gsg_drm_saved_crtc = saved;

	for (k = 0; k < 2; k++) {
		if (gsg_buf_create(&gsg_drm_bufs[k], gsg_drm_mode.hdisplay, gsg_drm_mode.vdisplay) < 0) goto fail;
	}

	memset(&set, 0, sizeof(set));
	set.crtc_id = gsg_drm_crtc_id;
	set.fb_id = gsg_drm_bufs[0].fb_id;
	set.set_connectors_ptr = (uintptr_t)&gsg_drm_connector_id;
	set.count_connectors = 1;
	set.mode_valid = 1;
	set.mode = gsg_drm_mode;
	if (ioctl(gsg_drm_fd, GSG_DRM_IOCTL_SETCRTC, &set) < 0) {
		buildprintf("GameStation: DRM SETCRTC failed: %s\n", strerror(errno));
		goto fail;
	}

	gsg_drm_back = 1;
	gsg_drm_flip_pending = 0;
	gsg_drm_overlay_failed = 0;
	gsg_drm_active = 1;
	buildprintf("GameStation: direct DRM presenter on connector %u, crtc %u, %ux%u@%u.\n",
		gsg_drm_connector_id, gsg_drm_crtc_id, gsg_drm_mode.hdisplay, gsg_drm_mode.vdisplay,
		gsg_drm_mode.vrefresh);
	return 1;

fail:
	buildprintf("GameStation: direct DRM setup failed: %s\n", strerror(errno));
	for (k = 0; k < 2; k++) gsg_buf_free(&gsg_drm_bufs[k]);
nodrm:
	free(crtcs);
	free(connectors);
	gsg_drm_fd = -1;
	gsg_drm_failed = 1;
	return 0;
}

// Menus keep the frame's aspect ratio (black bars); gameplay fills the panel.
extern int gameactivated, escapetomenu;
static int gsg_in_menu(void);
static void gsg_compute_dest(int w, int h)
{
	int pw = gsg_drm_mode.hdisplay, ph = gsg_drm_mode.vdisplay;

	if (!gsg_in_menu()) {
		gsg_dst_x = gsg_dst_y = 0;
		gsg_dst_w = pw & ~1;
		gsg_dst_h = ph & ~1;
		return;
	}
	if ((int64_t)pw * h >= (int64_t)ph * w) {
		gsg_dst_h = ph;
		gsg_dst_w = (int)(((int64_t)ph * w / h) & ~1);
	} else {
		gsg_dst_w = pw;
		gsg_dst_h = (int)(((int64_t)pw * h / w) & ~1);
	}
	gsg_dst_x = (pw - gsg_dst_w) >> 1;
	gsg_dst_y = (ph - gsg_dst_h) >> 1;
}

// Moves presentation to a hardware-scaled overlay plane at the engine's
// resolution; falls back permanently (per mode) on any failure.
static void gsg_drm_overlay_try(int w, int h)
{
	struct gsg_drm_client_cap cap = { GSG_DRM_CLIENT_CAP_UNIVERSAL_PLANES, 1 };
	struct gsg_drm_plane_res pres;
	struct gsg_drm_set_plane set;
	uint32_t *planeIds, overlayPlane = 0, i, f;
	int k;

	gsg_drm_overlay_failed = 1;

	ioctl(gsg_drm_fd, GSG_DRM_IOCTL_SET_CLIENT_CAP, &cap); // best effort

	memset(&pres, 0, sizeof(pres));
	if (ioctl(gsg_drm_fd, GSG_DRM_IOCTL_GETPLANERES, &pres) < 0 || !pres.count_planes) return;
	planeIds = (uint32_t *)calloc(pres.count_planes, sizeof(uint32_t));
	if (!planeIds) return;
	pres.plane_id_ptr = (uintptr_t)planeIds;
	if (ioctl(gsg_drm_fd, GSG_DRM_IOCTL_GETPLANERES, &pres) < 0) { free(planeIds); return; }

	for (i = 0; i < pres.count_planes && !overlayPlane; i++) {
		struct gsg_drm_get_plane plane;
		uint32_t *formats;

		memset(&plane, 0, sizeof(plane));
		plane.plane_id = planeIds[i];
		if (ioctl(gsg_drm_fd, GSG_DRM_IOCTL_GETPLANE, &plane) < 0) continue;
		// Skip planes that can't drive our crtc or are already in use.
		if (!(plane.possible_crtcs & (1u << gsg_drm_crtc_index)) || plane.crtc_id) continue;

		formats = (uint32_t *)calloc(plane.count_format_types ? plane.count_format_types : 1, sizeof(uint32_t));
		if (!formats) continue;
		plane.format_type_ptr = (uintptr_t)formats;
		if (ioctl(gsg_drm_fd, GSG_DRM_IOCTL_GETPLANE, &plane) == 0) {
			for (f = 0; f < plane.count_format_types; f++) {
				if (formats[f] == GSG_DRM_FORMAT_RGB565) { overlayPlane = plane.plane_id; break; }
			}
		}
		free(formats);
	}
	free(planeIds);
	if (!overlayPlane) return;

	for (k = 0; k < 2; k++) {
		if (gsg_buf_create(&gsg_drm_overlay_bufs[k], w, h) < 0) goto fail;
	}

	gsg_compute_dest(w, h);

	memset(&set, 0, sizeof(set));
	set.plane_id = overlayPlane;
	set.crtc_id = gsg_drm_crtc_id;
	set.fb_id = gsg_drm_overlay_bufs[0].fb_id;
	set.crtc_x = gsg_dst_x;
	set.crtc_y = gsg_dst_y;
	set.crtc_w = gsg_dst_w;
	set.crtc_h = gsg_dst_h;
	set.src_w = (uint32_t)w << 16;
	set.src_h = (uint32_t)h << 16;
	if (ioctl(gsg_drm_fd, GSG_DRM_IOCTL_SETPLANE, &set) < 0) goto fail;

	gsg_drm_overlay_plane = overlayPlane;
	gsg_drm_overlay_w = w;
	gsg_drm_overlay_h = h;
	gsg_drm_overlay_back = 1;
	gsg_drm_overlay_active = 1;
	buildprintf("GameStation: hardware-scaled overlay plane %u at %dx%d -> %dx%d.\n",
		overlayPlane, w, h, gsg_dst_w, gsg_dst_h);
	return;

fail:
	buildprintf("GameStation: overlay plane setup failed (%s); using CPU scaling.\n", strerror(errno));
	for (k = 0; k < 2; k++) gsg_buf_free(&gsg_drm_overlay_bufs[k]);
}

// 8-bit -> RGB565, no scaling.
static void gsg_convert(uint8_t *dst, uint32_t dpitch, const uint8_t *src, int spitch,
	int w, int h, const uint16_t *pal)
{
	int x, y;
	for (y = 0; y < h; y++) {
		uint16_t *d = (uint16_t *)(dst + (size_t)y * dpitch);
		const uint8_t *s = src + (size_t)y * spitch;
		for (x = 0; x + 1 < w; x += 2) {
			*(uint32_t *)(d + x) = (uint32_t)pal[s[x]] | ((uint32_t)pal[s[x + 1]] << 16);
		}
		if (x < w) d[x] = pal[s[x]];
	}
}

// 8-bit -> RGB565 with nearest-neighbour scaling into the centred rectangle.
// Each distinct source row is converted once to a cached line and then
// copied, since the dumb buffer is write-combined (slow to read back).
static void gsg_convert_scaled(uint8_t *dst, uint32_t dpitch, const uint8_t *src, int spitch,
	int w, int h, const uint16_t *pal)
{
	int x, y, lastsy = -1;

	if (gsg_map_dw != gsg_dst_w || gsg_map_dh != gsg_dst_h) {
		gsg_map_dw = gsg_dst_w; gsg_map_dh = gsg_dst_h;
		gsg_map_w = 0;
		gsg_clear_pending = 2; // both buffers may hold stale bars
	}
	if (gsg_clear_pending) {
		memset(dst, 0, (size_t)gsg_drm_bufs[0].size);
		gsg_clear_pending--;
	}
	if (gsg_map_w != w || gsg_map_h != h || !gsg_xmap) {
		free(gsg_xmap); free(gsg_ymap); free(gsg_linebuf);
		gsg_xmap = (int *)malloc(gsg_dst_w * sizeof(int));
		gsg_ymap = (int *)malloc(gsg_dst_h * sizeof(int));
		gsg_linebuf = (uint16_t *)malloc(gsg_dst_w * sizeof(uint16_t));
		if (!gsg_xmap || !gsg_ymap || !gsg_linebuf) return;
		for (x = 0; x < gsg_dst_w; x++) gsg_xmap[x] = (int)((int64_t)x * w / gsg_dst_w);
		for (y = 0; y < gsg_dst_h; y++) gsg_ymap[y] = (int)((int64_t)y * h / gsg_dst_h);
		gsg_map_w = w; gsg_map_h = h;
	}

	for (y = 0; y < gsg_dst_h; y++) {
		uint8_t *d = dst + (size_t)(gsg_dst_y + y) * dpitch + (size_t)gsg_dst_x * 2;
		if (gsg_ymap[y] != lastsy) {
			const uint8_t *s = src + (size_t)gsg_ymap[y] * spitch;
			for (x = 0; x < gsg_dst_w; x++) gsg_linebuf[x] = pal[s[gsg_xmap[x]]];
			lastsy = gsg_ymap[y];
		}
		memcpy(d, gsg_linebuf, (size_t)gsg_dst_w * 2);
	}
}

// Presents an 8-bit frame. Palette comes from curpalettefaded.
static void gsg_drm_present(const uint8_t *frame, int pitch, int w, int h)
{
	uint16_t pal[256];
	int i;

	for (i = 0; i < 256; i++) {
		pal[i] = (uint16_t)(((curpalettefaded[i].r >> 3) << 11) |
			((curpalettefaded[i].g >> 2) << 5) | (curpalettefaded[i].b >> 3));
	}

	if (gsg_drm_overlay_active && (gsg_drm_overlay_w != w || gsg_drm_overlay_h != h)) {
		gsg_drm_overlay_teardown();
		gsg_drm_overlay_failed = 0;
	}
	if (!gsg_drm_overlay_active && !gsg_drm_overlay_failed) gsg_drm_overlay_try(w, h);

	if (gsg_drm_overlay_active) {
		struct gsg_drm_buf *b = &gsg_drm_overlay_bufs[gsg_drm_overlay_back];
		struct gsg_drm_wait_vblank vbl = { (int32_t)(gsg_drm_crtc_index << 1), 1, 0, 0 };
		struct gsg_drm_set_plane set;

		// Pace to vblank so the back buffer is never on screen mid-write.
		ioctl(gsg_drm_fd, GSG_DRM_IOCTL_WAIT_VBLANK, &vbl);
		gsg_compute_dest(w, h);
		gsg_convert((uint8_t *)b->map, b->pitch, frame, pitch, w, h, pal);

		memset(&set, 0, sizeof(set));
		set.plane_id = gsg_drm_overlay_plane;
		set.crtc_id = gsg_drm_crtc_id;
		set.fb_id = b->fb_id;
		set.crtc_x = gsg_dst_x;
		set.crtc_y = gsg_dst_y;
		set.crtc_w = gsg_dst_w;
		set.crtc_h = gsg_dst_h;
		set.src_w = (uint32_t)w << 16;
		set.src_h = (uint32_t)h << 16;
		if (ioctl(gsg_drm_fd, GSG_DRM_IOCTL_SETPLANE, &set) == 0) gsg_drm_overlay_back ^= 1;
	} else {
		struct gsg_drm_buf *b = &gsg_drm_bufs[gsg_drm_back];
		struct gsg_drm_page_flip flip;

		gsg_compute_dest(w, h);
		gsg_drm_wait_flip();
		gsg_convert_scaled((uint8_t *)b->map, b->pitch, frame, pitch, w, h, pal);

		memset(&flip, 0, sizeof(flip));
		flip.crtc_id = gsg_drm_crtc_id;
		flip.fb_id = b->fb_id;
		flip.flags = GSG_DRM_PAGE_FLIP_EVENT;
		if (ioctl(gsg_drm_fd, GSG_DRM_IOCTL_PAGE_FLIP, &flip) == 0) {
			gsg_drm_flip_pending = 1;
			gsg_drm_back ^= 1;
		}
	}
}


// ---- Input -----------------------------------------------------------------

// Probing every /dev/input/event* node stalls the main loop for ~180 ms on
// this device, so periodic rescans only probe when the kernel's input device
// list changes (plus a few settle cycles for late /dev nodes).
struct gsg_devscan {
	uint32_t hash;
	int settle;
};

static int gsg_input_devices_changed(struct gsg_devscan *scan)
{
	char buf[1024];
	ssize_t got, i;
	uint32_t hash = 2166136261u;
	int fd = open("/proc/bus/input/devices", O_RDONLY | O_CLOEXEC);

	if (fd < 0) return 1;
	while ((got = read(fd, buf, sizeof(buf))) > 0) {
		for (i = 0; i < got; i++) hash = (hash ^ (uint8_t)buf[i]) * 16777619u;
	}
	close(fd);

	if (!scan->hash || scan->hash != hash) {
		scan->hash = hash ? hash : 1;
		scan->settle = 3;
		return 1;
	}
	if (scan->settle > 0) {
		scan->settle--;
		return 1;
	}
	return 0;
}

static void gsg_push_key(SDL_Scancode scancode, int down, uint32_t timestamp)
{
	SDL_Event key;
	memset(&key, 0, sizeof(key));
	key.type = down ? SDL_KEYDOWN : SDL_KEYUP;
	key.key.type = key.type;
	key.key.timestamp = timestamp;
	key.key.state = down ? SDL_PRESSED : SDL_RELEASED;
	key.key.keysym.scancode = scancode;
	key.key.keysym.sym = SDL_SCANCODE_TO_KEYCODE(scancode);
	SDL_PushEvent(&key);
}

// The game polls keystatus[] once per frame, so a down+up pair delivered in
// one event pump is never seen. Hold the key for a short while instead.
static SDL_Scancode gsg_tap_sc[4];
static uint32_t gsg_tap_release[4];
static int gsg_tap_count;

static void gsg_tap_key(SDL_Scancode scancode)
{
	if (gsg_tap_count >= (int)Barraylen(gsg_tap_sc)) return;
	gsg_push_key(scancode, 1, SDL_GetTicks());
	gsg_tap_sc[gsg_tap_count] = scancode;
	gsg_tap_release[gsg_tap_count++] = SDL_GetTicks() + 100;
}

static void gsg_tap_service(void)
{
	uint32_t now = SDL_GetTicks();
	int i;

	for (i = 0; i < gsg_tap_count; i++) {
		if ((int32_t)(now - gsg_tap_release[i]) < 0) continue;
		gsg_push_key(gsg_tap_sc[i], 0, now);
		gsg_tap_sc[i] = gsg_tap_sc[--gsg_tap_count];
		gsg_tap_release[i] = gsg_tap_release[gsg_tap_count];
		i--;
	}
}

// Volume keys: in game mode the OS remaps them to controller A / D-pad down /
// the Down arrow while still emitting the real key on zadc-keys. A matching
// game input within this window is a phantom.
static uint32_t gsg_lastVolumeKeyMs[2]; // KEY_VOLUMEDOWN / KEY_VOLUMEUP

static int gsg_volume_key_recent(int code)
{
	uint32_t last = gsg_lastVolumeKeyMs[code == KEY_VOLUMEDOWN ? 0 : 1];
	return last && (uint32_t)(SDL_GetTicks() - last) < 150;
}

extern int gameactivated, escapetomenu;
extern void shutdowngame(void);
static int gsg_home_quit;

// Menus (including the paused-game menu) are on screen.
static int gsg_in_menu(void)
{
	return gameactivated == 0 || escapetomenu == 1;
}

// Home button: quits the game when a menu is showing; during play it opens
// the menu with one tap of Escape. The raw joystick and mapped-controller
// paths can both fire for one press.
static void gsg_home_pressed(void)
{
	static uint32_t last;
	uint32_t now = SDL_GetTicks();
	if (last && (uint32_t)(now - last) < 250) return;
	last = now;
	if (gsg_input_debug) buildputs("GSGDBG Home\n");
	if (gsg_in_menu()) gsg_home_quit = 1;
	else gsg_tap_key(SDL_SCANCODE_ESCAPE);
}

// ---- Numeric keypad ----
// The keypad reports standard keycodes (numpad 0-9 plus KEY_9 for '*' and
// KEY_0 for '#') on an agpio-keys node SDL never delivers to the game on this
// device. Read agpio-keys nodes passively and inject 1-9, 0, Keypad * and
// Keypad / as keyboard keys.
static int gsg_keypad_fds[8];
static int gsg_keypad_nodes[8];
static int gsg_keypad_is_zadc[8];
static int gsg_keypad_is_pad[8];
static int gsg_keypad_fd_count;
static uint32_t gsg_keypad_nextscan;

// The wireless gamepad ("LiteStar PC-GamePad") reports its keypad "1" as raw
// joystick button 25, which is the console's Home number, so that raw button
// must not act as Home when it comes from the pad. The pad's real Home is the
// mapped misc1 button (b29, KEY_HOME).
static int gsg_joystick_is_pad(SDL_JoystickID which)
{
	SDL_Joystick *joy = SDL_JoystickFromInstanceID(which);
	const char *name = joy ? SDL_JoystickName(joy) : NULL;
	return name && strstr(name, "LiteStar") != NULL;
}

static void gsg_keypad_try_open(void)
{
	static struct gsg_devscan devscan;
	uint32_t now = SDL_GetTicks();
	int i, j;

	if ((int32_t)(now - gsg_keypad_nextscan) < 0) return;
	gsg_keypad_nextscan = now + 2000;
	if (!gsg_input_devices_changed(&devscan)) return;

	for (i = 0; i < 32 && gsg_keypad_fd_count < (int)Barraylen(gsg_keypad_fds); i++) {
		char path[40], name[128] = "";
		int already = 0, fd;

		for (j = 0; j < gsg_keypad_fd_count; j++) {
			if (gsg_keypad_nodes[j] == i) { already = 1; break; }
		}
		if (already) continue;

		snprintf(path, sizeof(path), "/dev/input/event%d", i);
		fd = open(path, O_RDONLY | O_NONBLOCK | O_CLOEXEC);
		if (fd < 0) continue;
		if (ioctl(fd, EVIOCGNAME(sizeof(name)), name) < 0) name[0] = '\0';

		if (strcmp(name, "agpio-keys") == 0 || strcmp(name, "zadc-keys") == 0 || strstr(name, "LiteStar")) {
			gsg_keypad_is_zadc[gsg_keypad_fd_count] = name[0] == 'z';
			gsg_keypad_is_pad[gsg_keypad_fd_count] = strstr(name, "LiteStar") != NULL;
			gsg_keypad_nodes[gsg_keypad_fd_count] = i;
			gsg_keypad_fds[gsg_keypad_fd_count++] = fd;
			buildprintf("GameStation: input watch on %s ('%s'), passive.\n", path, name);
			continue;
		}
		close(fd);
	}
}

// Start/Select/Credit -> Escape. SDL and the direct evdev reader can both
// report one press, so debounce.
static void gsg_menu_tap(void)
{
	static uint32_t last;
	uint32_t now = SDL_GetTicks();

	if (last && (int32_t)(now - last) < 250) return;
	last = now;
	gsg_tap_key(SDL_SCANCODE_ESCAPE);
}

static void gsg_keypad_poll(void)
{
	int i;

	if (gsg_keypad_fd_count < (int)Barraylen(gsg_keypad_fds)) gsg_keypad_try_open();

	for (i = 0; i < gsg_keypad_fd_count; i++) {
		struct input_event ev;
		ssize_t result;

		while ((result = read(gsg_keypad_fds[i], &ev, sizeof(ev))) == sizeof(ev)) {
			uint32_t ms;
			SDL_Scancode sc = SDL_SCANCODE_UNKNOWN;

			if (gsg_input_debug && ev.type != EV_SYN)
				buildprintf("GSGDBG keypad raw type=%u code=%u value=%d\n", ev.type, ev.code, ev.value);
			if (ev.type != EV_KEY || ev.value > 1) continue;

			// On the pad only the keypad keys apply; its buttons (BTN_TR etc.)
			// are real gamepad buttons handled through SDL, not front-panel keys.
			if (gsg_keypad_is_pad[i] && (ev.code == BTN_TR ||
				ev.code == BTN_MODE || ev.code == KEY_Q)) continue;
			if (gsg_keypad_is_zadc[i]) {
				if (ev.code == KEY_VOLUMEDOWN || ev.code == KEY_VOLUMEUP)
					gsg_lastVolumeKeyMs[ev.code == KEY_VOLUMEDOWN ? 0 : 1] = SDL_GetTicks();
				continue;
			}
			if (ev.code == KEY_VOLUMEDOWN || ev.code == KEY_VOLUMEUP) continue;

			// Front-panel buttons SDL does not deliver reliably (codes verified
			// on device): Home, Start (BTN_TR), Select/Credit (BTN_MODE), Settings.
			switch (ev.code) {
				case KEY_HOME:
					if (ev.value == 1) gsg_home_pressed();
					continue;
				case BTN_TR:
				case BTN_MODE:
					if (ev.value == 1) gsg_menu_tap();
					continue;
				case KEY_Q:   sc = SDL_SCANCODE_TAB; break; // Settings: automap
				case KEY_KP1: sc = SDL_SCANCODE_1; break;
				case KEY_KP2: sc = SDL_SCANCODE_2; break;
				case KEY_KP3: sc = SDL_SCANCODE_3; break;
				case KEY_KP4: sc = SDL_SCANCODE_4; break;
				case KEY_KP5: sc = SDL_SCANCODE_5; break;
				case KEY_KP6: sc = SDL_SCANCODE_6; break;
				case KEY_KP7: sc = SDL_SCANCODE_7; break;
				case KEY_KP8: sc = SDL_SCANCODE_8; break;
				case KEY_KP9: sc = SDL_SCANCODE_9; break;
				case KEY_KP0: sc = SDL_SCANCODE_0; break;
				case KEY_9:   sc = SDL_SCANCODE_KP_MULTIPLY; break; // '*'
				case KEY_0:   sc = SDL_SCANCODE_KP_DIVIDE; break;   // '#'
			}
			if (sc == SDL_SCANCODE_UNKNOWN) continue;
			ms = (uint32_t)ev.time.tv_sec * 1000u + (uint32_t)ev.time.tv_usec / 1000u;
			gsg_push_key(sc, ev.value, ms);
		}

		if (result < 0 && errno != EAGAIN && errno != EWOULDBLOCK) {
			close(gsg_keypad_fds[i]);
			gsg_keypad_fds[i] = gsg_keypad_fds[--gsg_keypad_fd_count];
			gsg_keypad_nodes[i] = gsg_keypad_nodes[gsg_keypad_fd_count];
			gsg_keypad_is_zadc[i] = gsg_keypad_is_zadc[gsg_keypad_fd_count];
			gsg_keypad_is_pad[i] = gsg_keypad_is_pad[gsg_keypad_fd_count];
			--i;
		}
	}
}

// ---- Trackball ----
// The bundled SDK SDL2's KMSDRM input never surfaces the USB trackball
// ("XC Track Ball"), so read it directly and inject SDL mouse events. It
// reports ball motion on the vendor-quirk REL_Z/REL_RX axes. The paired
// wireless gamepad ("LiteStar PC-GamePad") carries a trackball on the same
// axes, read passively (no EVIOCGRAB) so SDL keeps the pad's buttons.
static int gsg_trackball_fd = -1, gsg_padtrackball_fd = -1;
static uint32_t gsg_trackball_nextscan, gsg_padtrackball_nextscan;

static void gsg_trackball_try_open(void)
{
	static struct gsg_devscan devscan;
	uint32_t now = SDL_GetTicks();
	int i;

	if (gsg_trackball_fd >= 0) return;
	if ((int32_t)(now - gsg_trackball_nextscan) < 0) return;
	gsg_trackball_nextscan = now + 2000;
	if (!gsg_input_devices_changed(&devscan)) return;

	for (i = 0; i < 32; i++) {
		char path[40], name[128] = "", lowered[128];
		size_t j;
		int fd;

		snprintf(path, sizeof(path), "/dev/input/event%d", i);
		fd = open(path, O_RDONLY | O_NONBLOCK | O_CLOEXEC);
		if (fd < 0) continue;
		if (ioctl(fd, EVIOCGNAME(sizeof(name)), name) < 0) name[0] = '\0';

		for (j = 0; name[j] && j < sizeof(lowered) - 1; j++) lowered[j] = (char)tolower((unsigned char)name[j]);
		lowered[j] = '\0';

		if (strstr(lowered, "track") && strstr(lowered, "ball")) {
			int grabbed = ioctl(fd, EVIOCGRAB, 1); // keep SDL's evdev from swallowing events
			gsg_trackball_fd = fd;
			buildprintf("GameStation: trackball on %s ('%s'), grab %s.\n", path, name,
				grabbed == 0 ? "ok" : strerror(errno));
			return;
		}
		close(fd);
	}
}

static void gsg_padtrackball_try_open(void)
{
	static struct gsg_devscan devscan;
	uint32_t now = SDL_GetTicks();
	int i;

	if (gsg_padtrackball_fd >= 0) return;
	if ((int32_t)(now - gsg_padtrackball_nextscan) < 0) return;
	gsg_padtrackball_nextscan = now + 2000;
	if (!gsg_input_devices_changed(&devscan)) return;

	for (i = 0; i < 32; i++) {
		char path[40], name[128] = "", lowered[128];
		size_t j;
		int fd;

		snprintf(path, sizeof(path), "/dev/input/event%d", i);
		fd = open(path, O_RDONLY | O_NONBLOCK | O_CLOEXEC);
		if (fd < 0) continue;
		if (ioctl(fd, EVIOCGNAME(sizeof(name)), name) < 0) name[0] = '\0';

		for (j = 0; name[j] && j < sizeof(lowered) - 1; j++) lowered[j] = (char)tolower((unsigned char)name[j]);
		lowered[j] = '\0';

		if (strstr(lowered, "litestar")) {
			uint8_t relbits[(REL_MAX + 8) / 8];
			memset(relbits, 0, sizeof(relbits));
			if (ioctl(fd, EVIOCGBIT(EV_REL, sizeof(relbits)), relbits) > 0 &&
				(relbits[REL_Z >> 3] & (1 << (REL_Z & 7))) &&
				(relbits[REL_RX >> 3] & (1 << (REL_RX & 7)))) {
				gsg_padtrackball_fd = fd;
				buildprintf("GameStation: gamepad trackball on %s ('%s'), passive.\n", path, name);
				return;
			}
		}
		close(fd);
	}
}

static void gsg_trackball_poll(void)
{
	int relX = 0, relY = 0;
	struct input_event ev;
	ssize_t result = 0;

	if (gsg_padtrackball_fd < 0) gsg_padtrackball_try_open();
	if (gsg_trackball_fd < 0) gsg_trackball_try_open();
	if (gsg_trackball_fd < 0 && gsg_padtrackball_fd < 0) return;

	if (gsg_padtrackball_fd >= 0) {
		while (read(gsg_padtrackball_fd, &ev, sizeof(ev)) == sizeof(ev)) {
			if (ev.type == EV_REL) {
				if (ev.code == REL_Z) relX += ev.value;
				else if (ev.code == REL_RX) relY += ev.value;
			}
		}
	}

	if (gsg_trackball_fd >= 0) {
		while ((result = read(gsg_trackball_fd, &ev, sizeof(ev))) == sizeof(ev)) {
			if (ev.type == EV_REL) {
				if (ev.code == REL_X || ev.code == REL_Z) relX += ev.value;
				else if (ev.code == REL_Y || ev.code == REL_RX) relY += ev.value;
			} else if (ev.type == EV_KEY && ev.value <= 1 &&
				(ev.code == BTN_LEFT || ev.code == BTN_RIGHT || ev.code == BTN_MIDDLE)) {
				SDL_Event button;
				memset(&button, 0, sizeof(button));
				button.type = ev.value ? SDL_MOUSEBUTTONDOWN : SDL_MOUSEBUTTONUP;
				button.button.type = button.type;
				button.button.timestamp = SDL_GetTicks();
				button.button.state = ev.value ? SDL_PRESSED : SDL_RELEASED;
				button.button.button = ev.code == BTN_LEFT ? SDL_BUTTON_LEFT
					: ev.code == BTN_RIGHT ? SDL_BUTTON_RIGHT : SDL_BUTTON_MIDDLE;
				SDL_PushEvent(&button);
			}
		}
		if (result < 0 && errno != EAGAIN && errno != EWOULDBLOCK) {
			close(gsg_trackball_fd);
			gsg_trackball_fd = -1;
		}
	}

	if (relX || relY) {
		SDL_Event motion;
		memset(&motion, 0, sizeof(motion));
		motion.type = SDL_MOUSEMOTION;
		motion.motion.type = SDL_MOUSEMOTION;
		motion.motion.timestamp = SDL_GetTicks();
		motion.motion.xrel = relX;
		motion.motion.yrel = relY;
		SDL_PushEvent(&motion);
	}
}

// Poll every direct-evdev device; called once per handleevents().
static void gsg_input_poll(void)
{
	gsg_tap_service();
	gsg_trackball_poll();
	gsg_keypad_poll();
}

// The menus are keyboard-only, so mirror the gamepad onto keys: D-pad ->
// arrows, A -> Enter, Start -> Escape. (A/B/X/Y also still drive the game's
// joystick button actions.) Returns nonzero if the event must be dropped.
static int gsg_controller_button(int button, int down)
{
	if (down && ((button == SDL_CONTROLLER_BUTTON_A && gsg_volume_key_recent(KEY_VOLUMEDOWN)) ||
		(button == SDL_CONTROLLER_BUTTON_DPAD_DOWN && gsg_volume_key_recent(KEY_VOLUMEUP)))) {
		if (gsg_input_debug) buildprintf("GSGDBG dropped phantom volume button=%d\n", button);
		return 1;
	}

	switch (button) {
		case SDL_CONTROLLER_BUTTON_MISC1:
			if (down) gsg_home_pressed();
			return 1;
		case SDL_CONTROLLER_BUTTON_DPAD_UP:    gsg_push_key(SDL_SCANCODE_UP, down, SDL_GetTicks()); break;
		case SDL_CONTROLLER_BUTTON_DPAD_DOWN:  gsg_push_key(SDL_SCANCODE_DOWN, down, SDL_GetTicks()); break;
		case SDL_CONTROLLER_BUTTON_DPAD_LEFT:  gsg_push_key(SDL_SCANCODE_LEFT, down, SDL_GetTicks()); break;
		case SDL_CONTROLLER_BUTTON_DPAD_RIGHT: gsg_push_key(SDL_SCANCODE_RIGHT, down, SDL_GetTicks()); break;
		case SDL_CONTROLLER_BUTTON_A:          gsg_push_key(SDL_SCANCODE_RETURN, down, SDL_GetTicks()); break;
		// B is Back in menus; during play it stays the game's "use" button.
		case SDL_CONTROLLER_BUTTON_B: {
			static int b_esc;
			if (down && gsg_in_menu()) b_esc = 1;
			if (b_esc) gsg_push_key(SDL_SCANCODE_ESCAPE, down, SDL_GetTicks());
			if (!down) b_esc = 0;
			break;
		}
		case SDL_CONTROLLER_BUTTON_START:
		case SDL_CONTROLLER_BUTTON_BACK:       if (down) gsg_menu_tap(); break;
	}
	return 0;
}
