/*
 * usdlwin.c - SDL3 window-system layer for Unicon's SDL graphics backend.
 *
 * Responsibilities: create and manage native windows, put a canvas's
 * pixels on screen, and translate SDL input events into the event model
 * the Unicon runtime expects (X11-style key symbols and characters,
 * mouse buttons 1-3, wheel, resize and close requests).
 *
 * All drawing happens in the canvas (ucanvas.c); a window only shows it.
 * Plain C, compiled outside rtt.
 */

#include "../h/define.h"
#include "../h/config.h"

#ifdef SDLGraphics

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>

#include <SDL3/SDL.h>
#ifdef __EMSCRIPTEN__
#include <emscripten.h>
#endif                                  /* __EMSCRIPTEN__ */

#include "../h/ucanvas.h"
#include "../h/usdlwin.h"

#define OWNER_PROP "unicon.usdlwin"

/* the lock the entry points take (see the end of the file) */
static SDL_Mutex *biglock;
static SDL_SpinLock biglock_init;

static void LOCK(void)
{
   if (biglock == NULL) {
      SDL_LockSpinlock(&biglock_init);
      if (biglock == NULL)
         biglock = SDL_CreateMutex();
      SDL_UnlockSpinlock(&biglock_init);
      }
   SDL_LockMutex(biglock);
}

static void UNLOCK(void)
{
   SDL_UnlockMutex(biglock);
}

void usdl_lock(void)
{
   LOCK();
}

void usdl_unlock(void)
{
   UNLOCK();
}

struct usdlwin {
   SDL_Window *win;
   SDL_Renderer *ren;
   SDL_Texture *tex;
   int tw, th;                          /* texture size */
   void *owner;
   int cursor;
   float wheel;                         /* fractional wheel motion */
   int redraw;                          /* window needs repainting */
   Uint64 last_present;
   int closing;                         /* closed; the main thread frees it */
   struct usdlwin *next;                /* in the list of open windows */
   int direct;                          /* an OpenGL window, no renderer */
   struct usdlgl *gl;                   /* the 3D context drawing for it */
   unsigned int gltex;                  /* the canvas, shown with OpenGL */
   int gltw, glth;                      /* its size */
   int glfull;                          /* upload all of the canvas next */
   int full;                            /* fullscreen=on */
   int state;                           /* USDL_STATE_*; the one window's
                                           and those in it */
   /* a window in the one window: see "Windows in the one window" */
   int inner;
   int x, y;                            /* the corner of its frame */
   int w, h;                            /* its size */
   float fit;                           /* below 1: drawn that much smaller */
   int plain;                           /* no title bar */
   int resizable;
   char *title;
   unsigned int bartex;                 /* its title bar */
   int paned;                           /* it shows panes: see gl_panes_l() */
   int barold;                          /* which is to be drawn again */
   int framed;                          /* it has a 3D frame not shown yet, */
   int wasframed;                       /* and had one at the time before */
   struct usdlwin *over;                /* the next one in front of it */
   int gltried;                         /* gl_convert_l was here */
   };

static struct usdlwin *windows;         /* open windows (see defer()) */

static int sdl_ready;
static char errbuf[512];

/* a phone or a tablet: its one window fills the screen */
#if defined(__ANDROID__) || (defined(__APPLE__) && TARGET_OS_IPHONE)
#define PhoneSystem 1
#endif                                  /* __ANDROID__ || iOS */

/*
 * onewin() - is this the phone window model: one window and one OpenGL
 * context for everything, 2D windows too (see "OpenGL for 3D windows"
 * below)?  Always on Android and iOS, and anywhere with
 * UNICON_ONEWINDOW=1, for testing.
 */
static int onewin(void)
{
#if defined(Graphics3D) && HAVE_LIBGL
#ifdef GraphicsGLES
   return 1;
#else                                   /* GraphicsGLES */
   static int one = -1;
   char *e;

   if (one < 0) {
      e = getenv("UNICON_ONEWINDOW");
      one = (e != NULL && *e != '\0' && *e != '0');
      }
   return one;
#endif                                  /* GraphicsGLES */
#else                                   /* Graphics3D && HAVE_LIBGL */
   return 0;
#endif                                  /* Graphics3D && HAVE_LIBGL */
}

/*
 * In the phone window model the window need not be what Unicon draws
 * on, nor count as Unicon does.  Unicon's window is the safe area, the
 * part of the SDL window that the system keeps clear of notches and of
 * its own controls, or with fullscreen=on all of the SDL window; appx,
 * appy is its corner in the SDL window.  A Unicon pixel is winunit units
 * of SDL's window sizes and positions: 1 where those are points (iOS),
 * and the display's scale where they are device pixels (Android).
 * Elsewhere the two are 0 and 1.
 */
static struct usdlwin *appuw;           /* the one window, or NULL */
static int winunit = 1;
static int appx, appy;
static SDL_Rect appsafe;                /* safe area in Unicon's window */
static int appgrown;                    /* larger than Unicon's window, */
static int appw, apph;                  /* which has this size, for others */
static int askedw, askedh;              /* the size it was given then */

/* the size of the one window without what was added for others */
static void app_winsize_l(int *w, int *h)
{
   if (appgrown) {
      *w = appw;
      *h = apph;
      }
   else
      SDL_GetWindowSize(appuw->win, w, h);
}

/*
 * to_unicon(x, y, ux, uy) - a position in a window as SDL's events have
 * it, in Unicon pixels.  Every position of an event goes through here.
 */
static void to_unicon(float x, float y, int *ux, int *uy)
{
   *ux = (int)((x - appx) / winunit);
   *uy = (int)((y - appy) / winunit);
}

/*
 * app_safe_l(r) - the safe area of the one window, in SDL's units.
 * UNICON_SAFEAREA=left,top,right,bottom takes that much more off each
 * side, to try a safe area where the system has none.
 */
static void app_safe_l(SDL_Rect *r)
{
   static int cut[4], asked;
   char *e;
   int ww, wh;

   if (!asked) {
      asked = 1;
      if ((e = getenv("UNICON_SAFEAREA")) != NULL)
         sscanf(e, "%d,%d,%d,%d", &cut[0], &cut[1], &cut[2], &cut[3]);
      }
   app_winsize_l(&ww, &wh);
   if (appgrown || !SDL_GetWindowSafeArea(appuw->win, r)) {
      r->x = r->y = 0;
      r->w = ww;
      r->h = wh;
      }
   r->x += cut[0];
   r->y += cut[1];
   r->w -= cut[0] + cut[2];
   r->h -= cut[1] + cut[3];
   if (r->w < winunit) r->w = winunit;
   if (r->h < winunit) r->h = winunit;
}

/*
 * app_area_l(r) - the part of the one window that Unicon draws on, in
 * SDL's units.
 */
static void app_area_l(SDL_Rect *r)
{
   if (appuw->full) {
      r->x = r->y = 0;
      SDL_GetWindowSize(appuw->win, &r->w, &r->h);
      if (r->w < winunit) r->w = winunit;
      if (r->h < winunit) r->h = winunit;
      }
   else
      app_safe_l(r);
}

/*
 * app_metrics_l() - the one window was made, or its size, safe area,
 * display or fullscreen changed: work out winunit, appx, appy and
 * appsafe again.  Unicon's safe area has only whole Unicon pixels.
 */
static void app_metrics_l(void)
{
   SDL_Rect r, s;
   int ww, wh, ow, oh, p = 1;

   SDL_GetWindowSize(appuw->win, &ww, &wh);
   if (SDL_GetWindowSizeInPixels(appuw->win, &ow, &oh) && ww > 0)
      p = (ow + ww / 2) / ww;           /* device pixels per unit */
   if (p < 1) p = 1;
   winunit = uc_get_scale() / p;
   if (winunit < 1) winunit = 1;
   app_area_l(&r);
   app_safe_l(&s);
   appx = r.x;
   appy = r.y;
   appsafe.x = (s.x - r.x + winunit - 1) / winunit;
   appsafe.y = (s.y - r.y + winunit - 1) / winunit;
   appsafe.w = (s.x - r.x + s.w) / winunit - appsafe.x;
   appsafe.h = (s.y - r.y + s.h) / winunit - appsafe.y;
}

/* app_size_l(w, h) - the size of Unicon's window in the one window */
static void app_size_l(int *w, int *h)
{
   SDL_Rect r;

   app_area_l(&r);
   *w = r.w / winunit;
   *h = r.h / winunit;
}

/*
 * On macOS, AppKit may only be used from the main thread, and SDL's
 * Cocoa layer crashes otherwise.  There, calls from other threads that
 * would touch the window system are refused (opening a window, reading
 * the clipboard) or deferred (changes to a window, see defer(); events
 * and presents happen when the main thread next polls).  Elsewhere SDL
 * is called from whichever thread asks, as Xlib is.
 */
static int offmain(void)
{
#ifdef __APPLE__
   return sdl_ready && !SDL_IsMainThread();
#else
   return 0;
#endif
}

/*
 * Calls from other threads that change a window are handed to the main
 * thread, which runs them, in order, the next time it handles events.
 * They do not wait for it, so a thread does not stop while the main
 * thread is busy, or waiting for that thread.  A window closed before
 * its turn comes is skipped.
 */
enum { D_CLOSE, D_TITLE, D_POSITION, D_SIZE, D_RESIZABLE, D_MINSIZE,
       D_SHOW, D_HIDE, D_RAISE, D_MINIMIZE, D_MAXIMIZE, D_RESTORE,
       D_CURSOR, D_WARP, D_CLIPBOARD, D_FULLSCREEN };

struct deferred {
   int op;
   struct usdlwin *uw;
   int a, b;
   char *s;                             /* title or clipboard text */
   };

static void close_l(struct usdlwin *uw);
static void forget_fingers(struct usdlwin *uw);
static void set_title_l(struct usdlwin *uw, char *title);
static void frame_offset(struct usdlwin *uw, int *left, int *top);
static void set_position_l(struct usdlwin *uw, int x, int y);
static void set_size_l(struct usdlwin *uw, int w, int h);
static void set_resizable_l(struct usdlwin *uw, int on);
static void set_min_size_l(struct usdlwin *uw, int w, int h);
static void set_fullscreen_l(struct usdlwin *uw, int on);
static void show_l(struct usdlwin *uw);
static void hide_l(struct usdlwin *uw);
static void raise_l(struct usdlwin *uw);
static void minimize_l(struct usdlwin *uw);
static void maximize_l(struct usdlwin *uw);
static void restore_l(struct usdlwin *uw);
static void set_cursor_l(struct usdlwin *uw, int shape);
static void warp_pointer_l(struct usdlwin *uw, int x, int y);
static int set_clipboard_l(char *s, int len);

/* windows in the one window: see there */
static struct usdlwin *inners;          /* back to front */
static struct usdlwin *hoverwin;        /* the one under the pointer */
static int appdirty;                    /* show the one window again */
static Uint64 appshown;                 /* when it was last shown */
static void inner_corner(struct usdlwin *uw, float *x, float *y);
static void inner_place_l(struct usdlwin *uw, int x, int y);
static void inner_raise_l(struct usdlwin *uw);
static int app_big(void);
static void app_fit_l(void);
static void app_state_l(struct usdlwin *uw, int state);
static void app_flush_l(void);
static int app_soon_l(void);
static void in_window(struct usdlwin *uw, float x, float y, int *ux, int *uy);

static int is_open(struct usdlwin *uw)
{
   struct usdlwin *w;
   for (w = windows; w; w = w->next)
      if (w == uw) return 1;
   return 0;
}

static void SDLCALL run_deferred(void *p)
{
   struct deferred *d = p;

   LOCK();
   if (d->op == D_CLIPBOARD)
      set_clipboard_l(d->s, d->a);
   else if (is_open(d->uw) && (d->op == D_CLOSE || !d->uw->closing))
      switch (d->op) {
         case D_CLOSE:      close_l(d->uw); break;
         case D_TITLE:      set_title_l(d->uw, d->s); break;
         case D_POSITION:   set_position_l(d->uw, d->a, d->b); break;
         case D_SIZE:       set_size_l(d->uw, d->a, d->b); break;
         case D_RESIZABLE:  set_resizable_l(d->uw, d->a); break;
         case D_MINSIZE:    set_min_size_l(d->uw, d->a, d->b); break;
         case D_FULLSCREEN: set_fullscreen_l(d->uw, d->a); break;
         case D_SHOW:       show_l(d->uw); break;
         case D_HIDE:       hide_l(d->uw); break;
         case D_RAISE:      raise_l(d->uw); break;
         case D_MINIMIZE:   minimize_l(d->uw); break;
         case D_MAXIMIZE:   maximize_l(d->uw); break;
         case D_RESTORE:    restore_l(d->uw); break;
         case D_CURSOR:     set_cursor_l(d->uw, d->a); break;
         case D_WARP:       warp_pointer_l(d->uw, d->a, d->b); break;
         }
   UNLOCK();
   free(d->s);
   free(d);
}

/*
 * Off the main thread, hand the call to it and return 1; otherwise 0,
 * and the caller does the work.  s (len bytes, or a string if len < 0)
 * is copied.
 */
static int defer(int op, struct usdlwin *uw, int a, int b, char *s, int len)
{
   struct deferred *d;

   if (!offmain()) return 0;
   d = calloc(1, sizeof(struct deferred));
   if (d == NULL) return 1;
   d->op = op;
   d->uw = uw;
   d->a = a;
   d->b = b;
   if (s != NULL) {
      if (len < 0) len = (int)strlen(s);
      if ((d->s = malloc(len + 1)) == NULL) { free(d); return 1; }
      memcpy(d->s, s, len);
      d->s[len] = '\0';
      if (op == D_CLIPBOARD) d->a = len;
      }
   if (!SDL_RunOnMainThread(run_deferred, d, false)) {
      free(d->s);
      free(d);
      }
   return 1;
}

/*
 * Translated events waiting to be returned (one SDL event can produce
 * several, e.g. a multi-character text input event).
 */
#define PENDMAX 64
static struct usdl_event pending[PENDMAX];
static int pend_head, pend_count;

static void push_event(struct usdl_event *ev)
{
   if (pend_count < PENDMAX) {
      pending[(pend_head + pend_count) % PENDMAX] = *ev;
      pend_count++;
      }
}

static int pop_event(struct usdl_event *ev)
{
   if (pend_count == 0) return 0;
   *ev = pending[pend_head];
   pend_head = (pend_head + 1) % PENDMAX;
   pend_count--;
   return 1;
}

char *usdl_error(void)
{
   return errbuf;
}

/*
 * Device pixels per Unicon pixel: the primary display's pixel density
 * (2 on a Retina display), or UNICON_SCALE if it is set.  Canvases are
 * kept at this resolution so text is as sharp as the display allows.
 */
/*
 * SDL's renderer may use OpenGL, making its own context current.  An
 * OpenGL context is current on one thread at a time, and SDL makes a
 * renderer's context current only on the thread that uses it, so after
 * each use the renderer's context is released (or a 3D window's context
 * made current again).  Any thread can then present or close a window.
 */
#if defined(Graphics3D) && HAVE_LIBGL
static SDL_Window *glwin;               /* hidden; 3D contexts need a window */
/* the context and the window it was current on: glwin or a 3D window */
#define GLSAVE SDL_GLContext glsaved = SDL_GL_GetCurrentContext(); \
   SDL_Window *glsavedwin = SDL_GL_GetCurrentWindow()
#define GLRESTORE do { \
   if (SDL_GL_GetCurrentContext() != glsaved || \
       SDL_GL_GetCurrentWindow() != glsavedwin) \
      SDL_GL_MakeCurrent(glsaved ? (glsavedwin ? glsavedwin : glwin) : NULL, \
                         glsaved); \
   } while (0)
static int gldirect;                    /* OpenGL windows can be made */
static int glbackground;                /* no drawing: see app_watch() */
static int gllosing;                    /* see usdl_gl_frame() */
static int gllost;                      /* the context is gone, and */
static int glquit;                      /* the program ends: app_watch() */
static int gl_lose_l(void);
static int glone_take(void);
static struct usdlwin *app_open_l(char *title, int x, int y, int w, int h,
                                  int flags, void *owner);
static void app_close_l(struct usdlwin *uw);
static void inner_close_l(struct usdlwin *uw);
static void app_compose_l(void);
static void gl_reset_l(void);
static bool SDLCALL app_watch(void *userdata, SDL_Event *e);
static void background_wait_l(void);
static void glattributes(void);
int usdl_gl_es(void);
static int gl_window_l(struct usdlwin *uw);
static void gl_present_l(struct usdlwin *uw, struct ucanvas *c,
                         struct usdlpane *pane, int npanes);
static void gl_forget_l(struct usdlwin *uw);
static void gl_unlink_l(struct usdlwin *uw);
#else                                   /* Graphics3D && HAVE_LIBGL */
#define GLSAVE
#define GLRESTORE do { \
   if (SDL_GL_GetCurrentContext() != NULL) SDL_GL_MakeCurrent(NULL, NULL); \
   } while (0)
#endif                                  /* Graphics3D && HAVE_LIBGL */

static int display_scale(void)
{
   const SDL_DisplayMode *m;
   char *e = getenv("UNICON_SCALE");
   int scale = 1;
   if (e != NULL && *e)
      scale = atoi(e);
   else if ((m = SDL_GetDesktopDisplayMode(SDL_GetPrimaryDisplay())) != NULL) {
      float d = m->pixel_density;
      /*
       * Android has a density of 1 and says how large things are to be
       * drawn in the display's content scale; in the phone window model
       * a Unicon pixel is that many device pixels.
       */
      if (onewin() && d < 1.5f)
         d = SDL_GetDisplayContentScale(SDL_GetPrimaryDisplay());
      scale = (int)(d + 0.5f);
      }
   if (scale < 1) scale = 1;
   if (scale > 4) scale = 4;
   return scale;
}

static int init_l(void)
{
   if (sdl_ready) return 1;
   /*
    * Unicon decides when windows go away and handles its own signals;
    * the first click on an inactive window is delivered, as under X11.
    */
   SDL_SetHint(SDL_HINT_QUIT_ON_LAST_WINDOW_CLOSE, "0");
   SDL_SetHint(SDL_HINT_NO_SIGNAL_HANDLERS, "1");
   SDL_SetHint(SDL_HINT_MOUSE_FOCUS_CLICKTHROUGH, "1");
#if defined(Graphics3D) && HAVE_LIBGL
   if (onewin()) {
      /* Android's back button is a key (see key_event()) */
      SDL_SetHint(SDL_HINT_ANDROID_TRAP_BACK_BUTTON, "1");
      SDL_AddEventWatch(app_watch, NULL);
      }
#ifndef _WIN32
   /*
    * On X11, SDL makes OpenGL ES contexts with EGL if told to; its own
    * renderers, of 2D windows, are then to use EGL too, since it has
    * OpenGL one way at a time.  On Windows the functions of opengl32.dll
    * reach only a context that WGL made, and SDL makes one unless it is
    * told otherwise.
    */
   if (usdl_gl_es()) {
      SDL_SetHint(SDL_HINT_OPENGL_ES_DRIVER, "1");
      SDL_SetHint(SDL_HINT_VIDEO_FORCE_EGL, "1");
      }
#endif                                  /* _WIN32 */
#endif                                  /* Graphics3D && HAVE_LIBGL */
   SDL_SetAppMetadata("Unicon", NULL, "org.unicon.iconx");
   if (!SDL_Init(SDL_INIT_VIDEO)) {
      snprintf(errbuf, sizeof(errbuf), "SDL_Init: %s", SDL_GetError());
      return 0;
      }
   sdl_ready = 1;
   uc_set_scale(display_scale());
   if (onewin()) {
      /* until there is a window to measure (app_metrics_l()) */
      const SDL_DisplayMode *m =
         SDL_GetDesktopDisplayMode(SDL_GetPrimaryDisplay());
      int p = (m != NULL) ? (int)(m->pixel_density + 0.5f) : 1;
      winunit = uc_get_scale() / (p < 1 ? 1 : p);
      if (winunit < 1) winunit = 1;
      }
   /*
    * Canvas drawing and the shared font cache take the same lock as
    * these entry points, so a thread drawing never meets a canvas that
    * an event is resizing, or a glyph another thread is making.
    */
   uc_set_lock(usdl_lock, usdl_unlock);
   return 1;
}

static void display_size_l(int *w, int *h)
{
   SDL_Rect r;
   *w = 1024; *h = 768;
   if (!usdl_init()) return;
   if (onewin() && appuw != NULL) {     /* the window is all there is */
      app_size_l(w, h);
      return;
      }
   if (SDL_GetDisplayBounds(SDL_GetPrimaryDisplay(), &r)) {
      *w = r.w / winunit;
      *h = r.h / winunit;
      }
}

/*
 * The Unicon pixels per inch of a window, or of the primary display if
 * it is NULL.  They are nominal: a unit of an iOS window is 1/163 inch,
 * on an iPad 1/132, and elsewhere the display's scale says how much
 * larger than 1/96 inch, on Android 1/160, SDL's units are to look.
 */
static int dpi_l(struct usdlwin *uw)
{
   double units;                        /* SDL's per inch */

   if (!usdl_init()) return 96;
#if defined(PhoneSystem) && defined(__APPLE__)
   (void)uw;
   units = SDL_IsTablet() ? 132 : 163;
#else                                   /* PhoneSystem && __APPLE__ */
   {
   float scale = 0, density = 0;

   if (uw != NULL) {
      scale = SDL_GetWindowDisplayScale(uw->win);
      density = SDL_GetWindowPixelDensity(uw->win);
      }
   if (scale > 0 && density > 0)
      scale /= density;
   else
      scale = SDL_GetDisplayContentScale(SDL_GetPrimaryDisplay());
   if (scale <= 0) scale = 1;
#ifdef PhoneSystem
   units = 160 * scale;
#else                                   /* PhoneSystem */
   units = 96 * scale;
#endif                                  /* PhoneSystem */
   }
#endif                                  /* PhoneSystem && __APPLE__ */
   return (int)(units / winunit + 0.5);
}

static struct usdlwin *lookup(SDL_WindowID id)
{
   SDL_Window *w = SDL_GetWindowFromID(id);
   if (w == NULL) return NULL;
   return SDL_GetPointerProperty(SDL_GetWindowProperties(w), OWNER_PROP,
                                 NULL);
}

#ifdef __APPLE__
#include <dlfcn.h>

/*
 * SDL's Metal renderer gives its layer no color space, and macOS then
 * shows the pixel values in the display's own color space.  On a wide
 * gamut (P3) display that makes colors more saturated than the sRGB
 * colors that X11, MS Windows and SDL elsewhere show.  Say that the
 * pixels are sRGB, so macOS converts them for the display.
 *
 * The layer is an Objective-C object.  The few calls needed are looked
 * up at run time (SDL has loaded the libraries), so that this file
 * stays C and needs nothing more to link.
 */
static void srgb_output(SDL_Renderer *ren)
{
   void *layer = SDL_GetRenderMetalLayer(ren);
   void *(*selname)(const char *) =
      (void *(*)(const char *))dlsym(RTLD_DEFAULT, "sel_registerName");
   void *(*getclass)(void *) =
      (void *(*)(void *))dlsym(RTLD_DEFAULT, "object_getClass");
   unsigned char (*responds)(void *, void *) =
      (unsigned char (*)(void *, void *))dlsym(RTLD_DEFAULT,
                                               "class_respondsToSelector");
   void (*send)(void *, void *, void *) =
      (void (*)(void *, void *, void *))dlsym(RTLD_DEFAULT, "objc_msgSend");
   void *(*csname)(void *) =
      (void *(*)(void *))dlsym(RTLD_DEFAULT, "CGColorSpaceCreateWithName");
   void (*csfree)(void *) =
      (void (*)(void *))dlsym(RTLD_DEFAULT, "CGColorSpaceRelease");
   void **srgb = (void **)dlsym(RTLD_DEFAULT, "kCGColorSpaceSRGB");
   void *sel, *cs;

   if (layer == NULL || selname == NULL || getclass == NULL ||
       responds == NULL || send == NULL || csname == NULL ||
       csfree == NULL || srgb == NULL)
      return;                           /* not Metal, or not found */
   sel = selname("setColorspace:");
   if (!responds(getclass(layer), sel) || (cs = csname(*srgb)) == NULL)
      return;
   send(layer, sel, cs);
   csfree(cs);
}
#endif                                  /* __APPLE__ */

static void place_l(struct usdlwin *uw, int x, int y, int flags);

/* give uw, a window that is not shown with OpenGL, a renderer */
static int renderer_l(struct usdlwin *uw)
{
   GLSAVE;
   uw->ren = SDL_CreateRenderer(uw->win, NULL);
   if (uw->ren == NULL)
      uw->ren = SDL_CreateRenderer(uw->win, SDL_SOFTWARE_RENDERER);
   GLRESTORE;
   if (uw->ren == NULL) return 0;
#ifdef __APPLE__
   srgb_output(uw->ren);
#endif                                  /* __APPLE__ */
   return 1;
}

static struct usdlwin *open_l(char *title, int x, int y, int w, int h,
                          int flags, void *owner)
{
   struct usdlwin *uw;
   SDL_WindowFlags wf = 0;

   if (!usdl_init()) return NULL;
   if (offmain()) {
      snprintf(errbuf, sizeof(errbuf),
               "windows can only be opened by the main thread");
      return NULL;
      }
#if defined(Graphics3D) && HAVE_LIBGL
   if (onewin())
      return app_open_l(title, x, y, w, h, flags, owner);
#endif                                  /* Graphics3D && HAVE_LIBGL */
   uw = calloc(1, sizeof(struct usdlwin));
   if (uw == NULL) return NULL;
   if (flags & USDL_RESIZABLE)  wf |= SDL_WINDOW_RESIZABLE;
   if (flags & USDL_BORDERLESS) wf |= SDL_WINDOW_BORDERLESS;
   if (flags & USDL_MINIMIZED)  wf |= SDL_WINDOW_MINIMIZED;
   if (flags & USDL_MAXIMIZED)  wf |= SDL_WINDOW_MAXIMIZED;
   if (uc_get_scale() > 1)      wf |= SDL_WINDOW_HIGH_PIXEL_DENSITY;
   wf |= SDL_WINDOW_HIDDEN;             /* shown once positioned */
   if (w < 1) w = 1;
   if (h < 1) h = 1;

#if defined(Graphics3D) && HAVE_LIBGL
   /*
    * A 3D window shows its frames with OpenGL and has no renderer: on
    * some systems (macOS) a window cannot be shown both ways.  If that
    * cannot be done, it is an ordinary window, and its frames are
    * copied into its canvas.
    */
   if ((flags & USDL_OPENGL) && gldirect) {
      glattributes();
      uw->win = SDL_CreateWindow(title ? title : "", w, h,
                                 wf | SDL_WINDOW_OPENGL);
      if (uw->win && !gl_window_l(uw)) {
         SDL_DestroyWindow(uw->win);
         uw->win = NULL;
         }
      }
   if (uw->win == NULL)
#endif                                  /* Graphics3D && HAVE_LIBGL */
   uw->win = SDL_CreateWindow(title ? title : "", w, h, wf);
   if (uw->win == NULL) {
      snprintf(errbuf, sizeof(errbuf), "SDL_CreateWindow: %s",
               SDL_GetError());
      free(uw);
      return NULL;
      }
   if (!uw->direct && !renderer_l(uw)) {
      snprintf(errbuf, sizeof(errbuf), "SDL_CreateRenderer: %s",
               SDL_GetError());
      SDL_DestroyWindow(uw->win);
      free(uw);
      return NULL;
      }
   SDL_SetPointerProperty(SDL_GetWindowProperties(uw->win), OWNER_PROP, uw);
   uw->owner = owner;
   uw->redraw = 1;
   uw->next = windows;
   windows = uw;
   place_l(uw, x, y, flags);
   SDL_StartTextInput(uw->win);
   return uw;
}

#ifdef GraphicsGLES
/*
 * A phone or a page has no place for the first window: it is where pos
 * says, and the others are beside it as on a screen.
 */
static int appposx, appposy;
#endif                                  /* GraphicsGLES */

/*
 * Put a new window, which is hidden, where it was asked for and show it.
 */
static void place_l(struct usdlwin *uw, int x, int y, int flags)
{
#ifdef GraphicsGLES
   appposx = (x == USDL_POS_UNDEFINED) ? 0 : x;
   appposy = (y == USDL_POS_UNDEFINED) ? 0 : y;
   x = y = USDL_POS_UNDEFINED;
#endif                                  /* GraphicsGLES */
   if (x != USDL_POS_UNDEFINED || y != USDL_POS_UNDEFINED)
      SDL_SetWindowPosition(uw->win,
         x == USDL_POS_UNDEFINED ? (int)SDL_WINDOWPOS_UNDEFINED : x,
         y == USDL_POS_UNDEFINED ? (int)SDL_WINDOWPOS_UNDEFINED : y);
   if (!(flags & USDL_HIDDEN)) {
      SDL_ShowWindow(uw->win);
      /*
       * The frame is known once the window is shown: move it so that
       * the frame, not the client area, is at the position asked for.
       */
      if (x != USDL_POS_UNDEFINED && y != USDL_POS_UNDEFINED) {
         int l, t;
         frame_offset(uw, &l, &t);
         if (l || t)
            SDL_SetWindowPosition(uw->win, x + l, y + t);
         }
      /*
       * A program started from a terminal is not the active
       * application on macOS; bring its new window to the front, as
       * a window manager does for a new X11 window.
       */
      if (!(flags & USDL_MINIMIZED))
         SDL_RaiseWindow(uw->win);
      }
}

static void close_l(struct usdlwin *uw)
{
   struct usdlwin **pp;
   int i;
   if (uw == NULL) return;
   /* drop pending events for this window */
   for (i = 0; uw->owner != NULL && i < pend_count; i++) {
      struct usdl_event *e = &pending[(pend_head + i) % PENDMAX];
      if (e->owner == uw->owner) e->type = USDL_EV_NONE;
      }
   forget_fingers(uw);
#if defined(Graphics3D) && HAVE_LIBGL
   gl_unlink_l(uw);
#endif                                  /* Graphics3D && HAVE_LIBGL */
   if (offmain()) {
      /*
       * The caller frees its window now; no more events go to it, and
       * the main thread destroys the SDL window.
       */
      if (!uw->inner)
         SDL_ClearProperty(SDL_GetWindowProperties(uw->win), OWNER_PROP);
      uw->owner = NULL;
      uw->closing = 1;
      defer(D_CLOSE, uw, 0, 0, NULL, 0);
      return;
      }
   for (pp = &windows; *pp; pp = &(*pp)->next)
      if (*pp == uw) { *pp = uw->next; break; }
#if defined(Graphics3D) && HAVE_LIBGL
   if (uw == appuw) {
      app_close_l(uw);
      return;
      }
   if (uw->inner) {
      inner_close_l(uw);
      return;
      }
   gl_forget_l(uw);
#endif                                  /* Graphics3D && HAVE_LIBGL */
   {
   GLSAVE;
   if (uw->tex) SDL_DestroyTexture(uw->tex);
   if (uw->ren) SDL_DestroyRenderer(uw->ren);
   GLRESTORE;
   }
   SDL_ClearProperty(SDL_GetWindowProperties(uw->win), OWNER_PROP);
   SDL_DestroyWindow(uw->win);
   free(uw);
}

static void set_title_l(struct usdlwin *uw, char *title)
{
   /* window labels are Latin-1 strings; SDL wants UTF-8 */
   char buf[1024];
   unsigned char *s = (unsigned char *)title;
   int i = 0;
   if (defer(D_TITLE, uw, 0, 0, title, -1)) return;
   if (uw->inner) {
      free(uw->title);
      uw->title = strdup(title);
      uw->barold = appdirty = 1;
      return;
      }
   for (; *s && i < (int)sizeof(buf) - 3; s++) {
      if (*s < 0x80) buf[i++] = *s;
      else {
         buf[i++] = 0xC0 | (*s >> 6);
         buf[i++] = 0x80 | (*s & 0x3F);
         }
      }
   buf[i] = '\0';
   SDL_SetWindowTitle(uw->win, buf);
}

/*
 * Use the pixels of a canvas as the window's icon (on macOS, the
 * application's Dock icon).
 */
static void set_icon_l(struct usdlwin *uw, struct ucanvas *c)
{
   SDL_Surface *s;
   if (uw == NULL || c == NULL || offmain() || uw->inner) return;
   s = SDL_CreateSurfaceFrom(c->pw, c->ph, SDL_PIXELFORMAT_XRGB8888,
                             c->px, c->pw * 4);
   if (s == NULL) return;
   SDL_SetWindowIcon(uw->win, s);
   SDL_DestroySurface(s);
}

/*
 * pos is the corner of the window's frame, as on X11 and Windows; SDL
 * places and reports the corner of the client area, inside the frame.
 * Where the frame is not known (no window manager, or it is not yet
 * mapped), the two are the same.
 */
static void frame_offset(struct usdlwin *uw, int *left, int *top)
{
   *left = *top = 0;
   if (!SDL_GetWindowBordersSize(uw->win, top, left, NULL, NULL))
      *left = *top = 0;
}

static void set_position_l(struct usdlwin *uw, int x, int y)
{
#ifndef GraphicsGLES
   int l, t;
#endif                                  /* GraphicsGLES */

   if (defer(D_POSITION, uw, x, y, NULL, 0)) return;
   if (uw->inner) {
      inner_place_l(uw, x, y);
      return;
      }
#ifdef GraphicsGLES
   appposx = x;
   appposy = y;
#else                                   /* GraphicsGLES */
   frame_offset(uw, &l, &t);
   SDL_SetWindowPosition(uw->win, x + l, y + t);
#endif                                  /* GraphicsGLES */
}

static void get_position_l(struct usdlwin *uw, int *x, int *y)
{
   int l, t;
#ifdef GraphicsGLES
   *x = appposx;
   *y = appposy;
   l = t = 0;
#else                                   /* GraphicsGLES */
   SDL_GetWindowPosition(uw->win, x, y);
   frame_offset(uw->inner ? appuw : uw, &l, &t);
#endif                                  /* GraphicsGLES */
   *x -= l;
   *y -= t;
   if (uw->inner) {
      *x += uw->x;
      *y += uw->y;
      }
}

static void set_size_l(struct usdlwin *uw, int w, int h)
{
   if (defer(D_SIZE, uw, w, h, NULL, 0)) return;
   if (w < 1) w = 1;
   if (h < 1) h = 1;
   uw->redraw = 1;
   if (uw->inner) {
      uw->w = w;
      uw->h = h;
      uw->barold = 1;
      app_fit_l();
      return;
      }
   if (uw == appuw && inners != NULL && !app_big()) {
      appw = w * winunit;
      apph = h * winunit;
      appgrown = 1;
      app_fit_l();
      return;
      }
   SDL_SetWindowSize(uw->win, w * winunit, h * winunit);
}

static void get_size_l(struct usdlwin *uw, int *w, int *h)
{
   if (uw == appuw)
      app_size_l(w, h);
   else if (uw->inner) {
      *w = uw->w;
      *h = uw->h;
      }
   else
      SDL_GetWindowSize(uw->win, w, h);
}

static void set_resizable_l(struct usdlwin *uw, int on)
{
   if (defer(D_RESIZABLE, uw, on, 0, NULL, 0)) return;
   uw->resizable = on;
   if (uw->inner) return;
   SDL_SetWindowResizable(uw->win, on ? true : false);
}

static void set_min_size_l(struct usdlwin *uw, int w, int h)
{
   if (defer(D_MINSIZE, uw, w, h, NULL, 0)) return;
   if (uw->inner) return;
   SDL_SetWindowMinimumSize(uw->win, w * winunit, h * winunit);
}

static void set_fullscreen_l(struct usdlwin *uw, int on)
{
   if (defer(D_FULLSCREEN, uw, on, 0, NULL, 0)) return;
   if (uw->inner) return;               /* it stays the size that it is */
   if (appgrown) {
      appgrown = 0;
      SDL_SetWindowSize(uw->win, appw, apph);
      }
   uw->full = on;
#ifndef PhoneSystem
   SDL_SetWindowFullscreen(uw->win, on ? true : false);
#endif                                  /* PhoneSystem */
   if (uw == appuw) {                   /* another part of it is Unicon's */
      if (!offmain()) SDL_SyncWindow(uw->win);
      app_metrics_l();
      uw->redraw = 1;
      if (inners != NULL)
         app_fit_l();
      }
}

static void show_l(struct usdlwin *uw)
{
   if (defer(D_SHOW, uw, 0, 0, NULL, 0)) return;
   if (uw->inner || uw == appuw) {
      app_state_l(uw, USDL_STATE_NORMAL);
      return;
      }
   SDL_ShowWindow(uw->win);
   uw->redraw = 1;
}

static void hide_l(struct usdlwin *uw)
{
   if (defer(D_HIDE, uw, 0, 0, NULL, 0)) return;
   if (uw->inner || uw == appuw) {
      app_state_l(uw, USDL_STATE_HIDDEN);
      return;
      }
   SDL_HideWindow(uw->win);
}

static void raise_l(struct usdlwin *uw)
{
   if (defer(D_RAISE, uw, 0, 0, NULL, 0)) return;
   if (uw->inner) {
      inner_raise_l(uw);
      return;
      }
   SDL_RaiseWindow(uw->win);
}

static void minimize_l(struct usdlwin *uw)
{
   if (defer(D_MINIMIZE, uw, 0, 0, NULL, 0)) return;
   if (uw->inner) {
      app_state_l(uw, USDL_STATE_ICONIC);
      return;
      }
   SDL_MinimizeWindow(uw->win);
}

static void maximize_l(struct usdlwin *uw)
{
   if (defer(D_MAXIMIZE, uw, 0, 0, NULL, 0)) return;
   if (uw->inner) {                     /* it stays the size that it is */
      app_state_l(uw, USDL_STATE_NORMAL);
      return;
      }
   SDL_MaximizeWindow(uw->win);
}

static void restore_l(struct usdlwin *uw)
{
   if (defer(D_RESTORE, uw, 0, 0, NULL, 0)) return;
   if (uw->inner) {
      app_state_l(uw, USDL_STATE_NORMAL);
      return;
      }
   SDL_RestoreWindow(uw->win);
}

/* SyncWindow handles events, which only the main thread may do */
static void sync_l(struct usdlwin *uw)
{
   if (uw && !offmain()) SDL_SyncWindow(uw->win);
#if defined(Graphics3D) && HAVE_LIBGL
   if (uw && !offmain()) background_wait_l();
#endif                                  /* Graphics3D && HAVE_LIBGL */
   if (uw && !offmain()) app_flush_l();
}

static int state_l(struct usdlwin *uw)
{
   SDL_WindowFlags f = SDL_GetWindowFlags(uw->win);
   if (uw->inner || (uw == appuw && uw->state == USDL_STATE_HIDDEN))
      return uw->state;
   if (f & SDL_WINDOW_HIDDEN)    return USDL_STATE_HIDDEN;
   if (f & SDL_WINDOW_MINIMIZED) return USDL_STATE_ICONIC;
   if (f & SDL_WINDOW_MAXIMIZED) return USDL_STATE_MAXIMIZED;
   return USDL_STATE_NORMAL;
}

/*
 * Put the canvas on screen.  Only the changed part of the canvas is
 * uploaded.  Unless force is set, presents are limited to one every
 * 30ms per window; the canvas stays dirty and a later call shows it.
 * (WFlush(), WSync() and waiting for an event force a present.)
 *
 * The canvas holds scale x scale device pixels per Unicon pixel; on a
 * high-density display they map one to one onto the window's pixels.
 */
static void present(struct usdlwin *uw, struct ucanvas *c, Uint64 now);

static void present_l(struct usdlwin *uw, struct ucanvas *c, int force,
                      struct usdlpane *pane, int npanes)
{
   Uint64 now;

   if (uw == NULL || c == NULL || offmain()) return;
   if (!c->dirty && !uw->redraw) return;
   now = SDL_GetTicks();
   if (!force && now - uw->last_present < 30) return;
#if defined(Graphics3D) && HAVE_LIBGL
   /* shown later, if nothing may be drawn now or another thread has the
      one context */
   if (onewin() && (glbackground || !glone_take())) return;
   if (uw->direct) {
      gl_present_l(uw, c, pane, npanes);
      uw->redraw = 0;
      uw->last_present = now;
      return;
      }
#endif                                  /* Graphics3D && HAVE_LIBGL */
   present(uw, c, now);
}

static void present(struct usdlwin *uw, struct ucanvas *c, Uint64 now)
{
   int ww, wh, ow, oh, vw, vh, s = c->scale;
   SDL_FRect src, dst;
   GLSAVE;

   if (uw->tex == NULL || uw->tw != c->pw || uw->th != c->ph) {
      if (uw->tex) SDL_DestroyTexture(uw->tex);
      uw->tex = SDL_CreateTexture(uw->ren, SDL_PIXELFORMAT_XRGB8888,
                                  SDL_TEXTUREACCESS_STREAMING, c->pw, c->ph);
      if (uw->tex == NULL) {
         GLRESTORE;
         return;
         }
      SDL_SetTextureScaleMode(uw->tex, (s > 1) ? SDL_SCALEMODE_LINEAR :
                                                 SDL_SCALEMODE_NEAREST);
      uw->tw = c->pw;
      uw->th = c->ph;
      SDL_UpdateTexture(uw->tex, NULL, c->px, c->pw * 4);
      }
   else if (c->dirty) {
      SDL_Rect d;
      int x0 = c->dx0 < 0 ? 0 : c->dx0, y0 = c->dy0 < 0 ? 0 : c->dy0;
      int x1 = c->dx1 >= c->width ? c->width - 1 : c->dx1;
      int y1 = c->dy1 >= c->height ? c->height - 1 : c->dy1;
      if (x0 <= x1 && y0 <= y1) {
         d.x = x0 * s; d.y = y0 * s;
         d.w = (x1 - x0 + 1) * s; d.h = (y1 - y0 + 1) * s;
         SDL_UpdateTexture(uw->tex, &d,
                           c->px + (long)d.y * c->pw + d.x, c->pw * 4);
         }
      }
   c->dirty = 0;

   /* the visible part of the canvas, in Unicon pixels */
   SDL_GetWindowSize(uw->win, &ww, &wh);
   if (!SDL_GetCurrentRenderOutputSize(uw->ren, &ow, &oh)) {
      ow = ww; oh = wh;
      }
   vw = ww < c->width ? ww : c->width;
   vh = wh < c->height ? wh : c->height;
   src.x = 0; src.y = 0;
   src.w = (float)(vw * s); src.h = (float)(vh * s);
   dst.x = 0; dst.y = 0;
   dst.w = (float)vw * ow / (ww > 0 ? ww : 1);
   dst.h = (float)vh * oh / (wh > 0 ? wh : 1);
   SDL_SetRenderDrawColor(uw->ren, 0, 0, 0, 255);
   SDL_RenderClear(uw->ren);
   SDL_RenderTexture(uw->ren, uw->tex, &src, &dst);
   SDL_RenderPresent(uw->ren);
   GLRESTORE;
   uw->redraw = 0;
   uw->last_present = now;
}

/*
 * Cursors.  SDL has one cursor for the application, so the cursor of the
 * window under the pointer is installed when the pointer enters it.
 */
static SDL_Cursor *cursors[12];

static void install_cursor(int shape)
{
   static SDL_SystemCursor map[12] = {
      SDL_SYSTEM_CURSOR_DEFAULT, SDL_SYSTEM_CURSOR_TEXT,
      SDL_SYSTEM_CURSOR_WAIT, SDL_SYSTEM_CURSOR_CROSSHAIR,
      SDL_SYSTEM_CURSOR_PROGRESS, SDL_SYSTEM_CURSOR_NWSE_RESIZE,
      SDL_SYSTEM_CURSOR_NESW_RESIZE, SDL_SYSTEM_CURSOR_EW_RESIZE,
      SDL_SYSTEM_CURSOR_NS_RESIZE, SDL_SYSTEM_CURSOR_MOVE,
      SDL_SYSTEM_CURSOR_NOT_ALLOWED, SDL_SYSTEM_CURSOR_POINTER };
   if (shape < 0 || shape >= 12) shape = 0;
   if (cursors[shape] == NULL)
      cursors[shape] = SDL_CreateSystemCursor(map[shape]);
   if (cursors[shape])
      SDL_SetCursor(cursors[shape]);
}

static void set_cursor_l(struct usdlwin *uw, int shape)
{
   if (defer(D_CURSOR, uw, shape, 0, NULL, 0)) {
      uw->cursor = shape;               /* reads back at once */
      return;
      }
   uw->cursor = shape;
   if (SDL_GetMouseFocus() == uw->win &&
       (inners == NULL || (hoverwin ? hoverwin : appuw) == uw))
      install_cursor(shape);
}

static void warp_pointer_l(struct usdlwin *uw, int x, int y)
{
   if (defer(D_WARP, uw, x, y, NULL, 0)) return;
   if (uw->inner) {
      float left, top;
      inner_corner(uw, &left, &top);
      SDL_WarpMouseInWindow(uw->win, (left + x * uw->fit) * winunit + appx,
                            (top + y * uw->fit) * winunit + appy);
      return;
      }
   SDL_WarpMouseInWindow(uw->win, (float)(x * winunit + appx),
                         (float)(y * winunit + appy));
}

/* pointer position relative to the window; 0 if it is unknown */
static int pointer_l(struct usdlwin *uw, int *x, int *y)
{
   float gx, gy;
   int wx, wy;
   SDL_GetGlobalMouseState(&gx, &gy);
   SDL_GetWindowPosition(uw->win, &wx, &wy);
   in_window(uw, (float)((int)gx - wx), (float)((int)gy - wy), x, y);
   return 1;
}

static void global_pointer_l(int *x, int *y)
{
   float gx = 0, gy = 0;
   if (usdl_init())
      SDL_GetGlobalMouseState(&gx, &gy);
   *x = (int)gx / winunit;
   *y = (int)gy / winunit;
}

/*
 * Clipboard text, converted between Unicon's Latin-1 and SDL's UTF-8.
 * usdl_get_clipboard returns a malloc'd string or NULL.
 */
static char *get_clipboard_l(void)
{
   char *u, *r;
   unsigned char *s;
   int i = 0;
   /* reading needs the main thread's answer, which may not come soon */
   if (!usdl_init() || offmain() || !SDL_HasClipboardText()) return NULL;
   u = SDL_GetClipboardText();
   if (u == NULL) return NULL;
   r = malloc(strlen(u) + 1);
   if (r != NULL) {
      for (s = (unsigned char *)u; *s; ) {
         if (*s < 0x80) r[i++] = *s++;
         else if ((*s & 0xE0) == 0xC0 && s[1]) {
            int cp = ((s[0] & 0x1F) << 6) | (s[1] & 0x3F);
            r[i++] = (cp < 256) ? cp : '?';
            s += 2;
            }
         else {                         /* outside Latin-1 */
            r[i++] = '?';
            s++;
            while ((*s & 0xC0) == 0x80) s++;
            }
         }
      r[i] = '\0';
      }
   SDL_free(u);
   return r;
}

static int set_clipboard_l(char *s, int len)
{
   char *u;
   int i, j = 0, ok;
   if (!usdl_init()) return 0;
   if (defer(D_CLIPBOARD, NULL, 0, 0, s, len)) return 1;
   u = malloc(2 * len + 1);
   if (u == NULL) return 0;
   for (i = 0; i < len; i++) {
      unsigned char c = s[i];
      if (c < 0x80) u[j++] = c;
      else {
         u[j++] = 0xC0 | (c >> 6);
         u[j++] = 0x80 | (c & 0x3F);
         }
      }
   u[j] = '\0';
   ok = SDL_SetClipboardText(u);
   free(u);
   return ok;
}

unsigned long usdl_ticks(void)
{
   return (unsigned long)SDL_GetTicks();
}

#if defined(PhoneSystem) && defined(__ANDROID__)
#include <jni.h>

/*
 * Vibrate for ms milliseconds.  The phone's own vibrator is a haptic
 * device of SDL's; those of game controllers may be listed with it.
 */
static void vibrate_l(float strength, int ms)
{
   static SDL_Haptic *vibrator;
   static int asked;
   JNIEnv *env;

   if (!asked) {
      asked = 1;
      if (SDL_InitSubSystem(SDL_INIT_HAPTIC)) {
         SDL_HapticID *ids = SDL_GetHaptics(NULL);
         const char *name;
         int i;

         for (i = 0; ids != NULL && ids[i] != 0 && vibrator == NULL; i++)
            if ((name = SDL_GetHapticNameForID(ids[i])) != NULL &&
                strcmp(name, "VIBRATOR_SERVICE") == 0)
               vibrator = SDL_OpenHaptic(ids[i]);
         SDL_free(ids);
         if (vibrator != NULL && !SDL_InitHapticRumble(vibrator)) {
            SDL_CloseHaptic(vibrator);
            vibrator = NULL;
            }
         }
      }
   if (vibrator == NULL) return;
   SDL_PlayHapticRumble(vibrator, strength, (Uint32)ms);
   /*
    * An app without the VIBRATE permission gets a Java exception, which
    * would end it at the next call to Java: say so in the log instead.
    */
   env = SDL_GetAndroidJNIEnv();
   if (env != NULL && (*env)->ExceptionCheck(env)) {
      (*env)->ExceptionDescribe(env);
      (*env)->ExceptionClear(env);
      }
}
#endif                                  /* PhoneSystem && __ANDROID__ */

#if defined(PhoneSystem) && defined(__APPLE__)
#include <CoreFoundation/CoreFoundation.h>
#include <objc/message.h>
#include <objc/runtime.h>

/*
 * On the main thread:
 *
 *    g = [[UIImpactFeedbackGenerator alloc] initWithStyle: style];
 *    [g impactOccurredWithIntensity: strength];
 *    [g release];
 *
 * An impact has a style and an intensity but no length.  A device that
 * has no Taptic Engine does nothing.
 */
static void SDLCALL impact(void *p)
{
   int volume = (int)(intptr_t)p;
   long style = (volume < 34) ? 0 : ((volume < 67) ? 1 : 2);
   Class c = objc_getClass("UIImpactFeedbackGenerator");
   id g;

   if (c == NULL) return;
   g = ((id (*)(Class, SEL))objc_msgSend)(c, sel_registerName("alloc"));
   g = ((id (*)(id, SEL, long))objc_msgSend)(g,
          sel_registerName("initWithStyle:"), style);
   if (g == NULL) return;
   ((void (*)(id, SEL, double))objc_msgSend)(g,
      sel_registerName("impactOccurredWithIntensity:"),
      0.4 + 0.6 * volume / 100);
   ((void (*)(id, SEL))objc_msgSend)(g, sel_registerName("release"));
}
#endif                                  /* PhoneSystem && __APPLE__ */

/*
 * usdl_alert(volume) - on a phone, vibrate: volume, 0 to 100, says how
 * hard, and how long from 10 to 120 milliseconds.  Returns 0 where there
 * is nothing to vibrate, on any other system.
 */
int usdl_alert(int volume)
{
#ifdef PhoneSystem
   if (volume < 0) volume = 0;
   if (volume > 100) volume = 100;
#ifdef __ANDROID__
   LOCK();
   if (usdl_init())
      vibrate_l(0.2f + 0.8f * volume / 100, 10 + 110 * volume / 100);
   UNLOCK();
#else                                   /* __ANDROID__ */
   if (usdl_init())
      SDL_RunOnMainThread(impact, (void *)(intptr_t)volume, false);
#endif                                  /* __ANDROID__ */
   return 1;
#else                                   /* PhoneSystem */
   (void)volume;
   return 0;
#endif                                  /* PhoneSystem */
}

/*
 * Sensors.  A sensor has values in a coordinate system of the device: x
 * to its right side, y to its top and z out of its screen, for the way it
 * is made to be held.  usdl_sensor() turns them with the display.
 */
#define S_TILT          0
#define S_ACCELERATION  1
#define S_ROTATION      2
#define S_BATTERY       3
#define NSENSORS        4

static const char *sensornames[NSENSORS] = {
   "tilt", "acceleration", "rotation", "battery"
   };

#ifndef __EMSCRIPTEN__
static SDL_Sensor *accelerometer, *gyroscope;
#endif                                  /* __EMSCRIPTEN__ */

#ifdef __EMSCRIPTEN__
/*
 * A page hears of motion in events, on a device that has the sensors.
 * Safari asks the user first, and only at a touch; other browsers with a
 * requestPermission() need no answer.  The acceleration has the opposite
 * sign on an iPhone or iPad, for which SDL does not allow.
 */
EM_JS(void, usdl_web_motion, (void), {
   if (Module.uniconMotion || typeof DeviceMotionEvent === "undefined")
      return;
   const m = Module.uniconMotion = { a : null, r : null };
   const sign = navigator.vendor.startsWith("Apple") ? -1 : 1;
   const moved = (e) => {
      const a = e.accelerationIncludingGravity;
      const r = e.rotationRate;
      if (a && a.x !== null)
         m.a = [sign * a.x, sign * a.y, sign * a.z];
      if (r && r.alpha !== null)
         m.r = [r.alpha, r.beta, r.gamma];
      };

   addEventListener("devicemotion", moved);
   if (DeviceMotionEvent.requestPermission) {
      const touched = () => {
         removeEventListener("touchend", touched, true);
         if (m.a)
            return;                     /* there are values already */
         DeviceMotionEvent.requestPermission().then((answer) => {
            if (answer === "granted") {
               removeEventListener("devicemotion", moved);
               addEventListener("devicemotion", moved);
               }
            }, () => {});
         };
      addEventListener("touchend", touched, true);
      }
   });

EM_JS(int, usdl_web_sensor, (int rotation, double *v), {
   const m = Module.uniconMotion;
   const from = m && (rotation ? m.r : m.a);
   if (!from)
      return 0;
   HEAPF64.set(from, Number(v) / 8);
   return 1;
   });

EM_JS(int, usdl_web_turns, (void), {
   const angle = screen.orientation ? screen.orientation.angle
                                    : (globalThis.orientation || 0);
   return Math.round(angle / 90) & 3;
   });
#endif                                  /* __EMSCRIPTEN__ */

static void sensors_init_l(void)
{
   static int asked;

   if (asked) return;
   asked = 1;
#ifdef __EMSCRIPTEN__
   usdl_web_motion();
#else                                   /* __EMSCRIPTEN__ */
   /* as init_l() says, which may not have run: Ctrl-C ends the program */
   SDL_SetHint(SDL_HINT_NO_SIGNAL_HANDLERS, "1");
   if (SDL_InitSubSystem(SDL_INIT_SENSOR)) {
      SDL_SensorID *ids = SDL_GetSensors(NULL);
      int i;

      SDL_SetEventEnabled(SDL_EVENT_SENSOR_UPDATE, false);
      for (i = 0; ids != NULL && ids[i] != 0; i++)
         switch (SDL_GetSensorTypeForID(ids[i])) {
            case SDL_SENSOR_ACCEL:
               if (accelerometer == NULL)
                  accelerometer = SDL_OpenSensor(ids[i]);
               break;
            case SDL_SENSOR_GYRO:
               if (gyroscope == NULL)
                  gyroscope = SDL_OpenSensor(ids[i]);
               break;
            default:
               break;
            }
      SDL_free(ids);
      /* the values are for the way that the display is turned */
      if (accelerometer != NULL || gyroscope != NULL)
         usdl_init();
      }
#endif                                  /* __EMSCRIPTEN__ */
}

/*
 * The last values of the accelerometer, in meters per second squared, or
 * the gyroscope, in degrees per second.  Returns 0 if there are none.
 */
static int sensor_read_l(int rotation, double *v)
{
#ifdef __EMSCRIPTEN__
   return usdl_web_sensor(rotation, v);
#else                                   /* __EMSCRIPTEN__ */
   SDL_Sensor *s = rotation ? gyroscope : accelerometer;
   float f[3];
   int i;

   if (s == NULL) return 0;
   SDL_UpdateSensors();
   if (!SDL_GetSensorData(s, f, 3)) return 0;
   for (i = 0; i < 3; i++)
      v[i] = rotation ? f[i] * 180 / SDL_PI_D : f[i];
   /* an accelerometer feels gravity: all zero is no value yet */
   return rotation || f[0] != 0 || f[1] != 0 || f[2] != 0;
#endif                                  /* __EMSCRIPTEN__ */
}

/*
 * How far the display is turned from the way the device is made to be
 * held, in quarter turns of the device to the left.
 */
static int display_turns_l(void)
{
#ifdef __EMSCRIPTEN__
   return usdl_web_turns();
#else                                   /* __EMSCRIPTEN__ */
   SDL_DisplayID d = SDL_GetPrimaryDisplay();
   int i, turns[2];
   SDL_DisplayOrientation o[2];

   o[0] = SDL_GetCurrentDisplayOrientation(d);
#ifdef __APPLE__
   o[1] = SDL_ORIENTATION_PORTRAIT;     /* of every iPhone and iPad */
#else                                   /* __APPLE__ */
   o[1] = SDL_GetNaturalDisplayOrientation(d);
#endif                                  /* __APPLE__ */
   for (i = 0; i < 2; i++)
      switch (o[i]) {
         case SDL_ORIENTATION_LANDSCAPE:         turns[i] = 1; break;
         case SDL_ORIENTATION_PORTRAIT_FLIPPED:  turns[i] = 2; break;
         case SDL_ORIENTATION_LANDSCAPE_FLIPPED: turns[i] = 3; break;
         default:                                turns[i] = 0; break;
         }
   return (turns[0] - turns[1]) & 3;
#endif                                  /* __EMSCRIPTEN__ */
}

#if defined(PhoneSystem) && defined(__ANDROID__)
/*
 * battery_current() - the current into the battery now in milliamperes,
 * less than 0 for one out of it; 0 if the phone does not tell.  Android
 * asks for microamperes, but some phones give milliamperes: a number too
 * small for a phone that is on is taken for those.
 */
static double battery_current(void)
{
   JNIEnv *env = SDL_GetAndroidJNIEnv();
   jobject app, manager = NULL;
   jclass c;
   jmethodID m;
   jint n = 0;

   if (env == NULL || (*env)->PushLocalFrame(env, 8) < 0) return 0;
   if ((app = (jobject)SDL_GetAndroidActivity()) != NULL) {
      c = (*env)->GetObjectClass(env, app);
      m = (*env)->GetMethodID(env, c, "getSystemService",
                              "(Ljava/lang/String;)Ljava/lang/Object;");
      if (m != NULL)
         manager = (*env)->CallObjectMethod(env, app, m,
                      (*env)->NewStringUTF(env, "batterymanager"));
      }
   if (!(*env)->ExceptionCheck(env) && manager != NULL) {
      c = (*env)->GetObjectClass(env, manager);
      m = (*env)->GetMethodID(env, c, "getIntProperty", "(I)I");
      if (m != NULL)                    /* BATTERY_PROPERTY_CURRENT_NOW */
         n = (*env)->CallIntMethod(env, manager, m, (jint)2);
      }
   if ((*env)->ExceptionCheck(env)) {
      (*env)->ExceptionClear(env);
      n = 0;
      }
   (*env)->PopLocalFrame(env, NULL);
   if (n == -2147483647 - 1) return 0;
   return (n > -10000 && n < 10000) ? n : n / 1000.0;
}
#endif                                  /* PhoneSystem && __ANDROID__ */

/*
 * battery_l(v) - the battery's charge in percent, 1 if the device is
 * plugged in, and on Android the current; 0 values if there is none.  The
 * system is asked at most once in a second, for a program may ask with
 * each frame.
 */
static int battery_l(double *v)
{
   static double last[USDL_SENSORVALUES];
   static int n;
   static Uint64 next;
   Uint64 now = SDL_GetTicks();
   int i, percent = -1;

   if (now >= next) {
      next = now + 1000;
      n = 0;
      switch (SDL_GetPowerInfo(NULL, &percent)) {
         case SDL_POWERSTATE_ON_BATTERY: last[1] = 0; break;
         case SDL_POWERSTATE_CHARGING:
         case SDL_POWERSTATE_CHARGED:    last[1] = 1; break;
         default:                        percent = -1; break;
         }
      if (percent >= 0) {
         last[0] = percent;
         n = 2;
#if defined(PhoneSystem) && defined(__ANDROID__)
         if ((last[2] = battery_current()) != 0) {
            n = 3;
            /* some phones count what leaves the battery */
            if (last[1] == 0 && last[2] > 0) last[2] = -last[2];
            }
#endif                                  /* PhoneSystem && __ANDROID__ */
         }
      }
   for (i = 0; i < n; i++)
      v[i] = last[i];
   return n;
}

/*
 * usdl_sensor(name, v) - put the last values of a sensor in v, which has
 * room for USDL_SENSORVALUES, and return how many there are; 0 if there is
 * no such sensor, or it has not given a value yet.  Its first use starts
 * it, and waits a moment for the first value.
 */
int usdl_sensor(const char *name, double *v)
{
   static int waited[NSENSORS];
   int i, id, got, turns;

   for (id = 0; id < NSENSORS && strcmp(name, sensornames[id]) != 0; id++)
      ;
   if (id == NSENSORS) return 0;
   if (id == S_BATTERY) {
      LOCK();
      got = battery_l(v);
      UNLOCK();
      return got;
      }
   LOCK();
   sensors_init_l();
   got = sensor_read_l(id == S_ROTATION, v);
   if (!got && !waited[id]) {
#ifndef __EMSCRIPTEN__
      if ((id == S_ROTATION ? gyroscope : accelerometer) == NULL) {
         UNLOCK();
         return 0;
         }
#endif                                  /* __EMSCRIPTEN__ */
      waited[id] = 1;
      for (i = 0; i < 25 && !got; i++) {
         UNLOCK();
         SDL_Delay(10);
         LOCK();
         got = sensor_read_l(id == S_ROTATION, v);
         }
      }
   turns = got ? display_turns_l() : 0;
   for (i = 0; i < turns; i++) {
      double x = v[0];
      v[0] = -v[1];
      v[1] = x;
      }
   if (got && id == S_TILT) {
      /*
       * What holds a device up points away from the ground.  A quick
       * shake is not tilt: come near a new value over 50 milliseconds.
       */
      static double up[3];
      static Uint64 last;
      Uint64 now = SDL_GetTicksNS();
      double part = (last == 0) ? 1.0
                                : 1.0 - exp(-(double)(now - last) / 50e6);

      last = now;
      for (i = 0; i < 3; i++)
         up[i] += part * (v[i] - up[i]);
      v[0] = atan2(-up[0], sqrt(up[1] * up[1] + up[2] * up[2]))
                * 180 / SDL_PI_D;
      v[1] = atan2(up[1], up[2]) * 180 / SDL_PI_D;
      }
   UNLOCK();
   return !got ? 0 : (id == S_TILT) ? 2 : 3;
}

/*
 * usdl_sensor_name(i) - the name of sensor i, counted from 0; NULL after
 * the last.  *there tells whether the device has it.
 */
const char *usdl_sensor_name(int i, int *there)
{
   double v[USDL_SENSORVALUES];

   if (i < 0 || i >= NSENSORS) return NULL;
   *there = usdl_sensor(sensornames[i], v) > 0;
   return sensornames[i];
}

/*
 * usdl_alert_volume() - the volume of an Alert() that is given none: on
 * a phone the middle one, as 0 is the bell's usual volume on X11.
 */
int usdl_alert_volume(void)
{
#ifdef PhoneSystem
   return 50;
#else                                   /* PhoneSystem */
   return 0;
#endif                                  /* PhoneSystem */
}

/*
 * ------------------------------------------------------------------
 * Event translation
 * ------------------------------------------------------------------
 */

static int mods_of(SDL_Keymod m)
{
   int r = 0;
   if (m & SDL_KMOD_SHIFT) r |= USDL_MOD_SHIFT;
   if (m & SDL_KMOD_CTRL)  r |= USDL_MOD_CTRL;
   if (m & (SDL_KMOD_ALT | SDL_KMOD_GUI)) r |= USDL_MOD_META;
   return r;
}

/*
 * Map a non-character key to its X11 keysym, which is what Unicon
 * programs (and keysyms.icn) use for "outboard" keys.  0 = not mapped.
 */
static int keysym_of(SDL_Keycode k, int shift, int numlock)
{
   if (k >= SDLK_F1 && k <= SDLK_F12) return 0xFFBE + (int)(k - SDLK_F1);
   if (k >= SDLK_F13 && k <= SDLK_F24) return 0xFFCA + (int)(k - SDLK_F13);
   /*
    * SDL3 keeps the keypad keycode (KP_8 and the rest) whether or not
    * Num Lock is on.  With Num Lock off those keys are navigation, and
    * they are not characters, so they would otherwise be dropped.
    * The values are the X11 keypad keysyms (XK_KP_Up and friends).
    * A Mac keypad has no Num Lock and always types digits, and SDL
    * never sets SDL_KMOD_NUM there.
    */
#ifdef __APPLE__
   numlock = 1;
#endif                                  /* __APPLE__ */
   if (!numlock) {
      switch (k) {
         case SDLK_KP_7:      return 0xFF95;  /* XK_KP_Home */
         case SDLK_KP_4:      return 0xFF96;  /* XK_KP_Left */
         case SDLK_KP_8:      return 0xFF97;  /* XK_KP_Up */
         case SDLK_KP_6:      return 0xFF98;  /* XK_KP_Right */
         case SDLK_KP_2:      return 0xFF99;  /* XK_KP_Down */
         case SDLK_KP_9:      return 0xFF9A;  /* XK_KP_Prior */
         case SDLK_KP_3:      return 0xFF9B;  /* XK_KP_Next */
         case SDLK_KP_1:      return 0xFF9C;  /* XK_KP_End */
         case SDLK_KP_5:      return 0xFF9D;  /* XK_KP_Begin */
         case SDLK_KP_0:      return 0xFF9E;  /* XK_KP_Insert */
         case SDLK_KP_PERIOD: return 0xFF9F;  /* XK_KP_Delete */
         default: break;
         }
      }
   switch (k) {
      case SDLK_HOME:        return 0xFF50;
      case SDLK_LEFT:        return 0xFF51;
      case SDLK_UP:          return 0xFF52;
      case SDLK_RIGHT:       return 0xFF53;
      case SDLK_DOWN:        return 0xFF54;
      case SDLK_PAGEUP:      return 0xFF55;
      case SDLK_PAGEDOWN:    return 0xFF56;
      case SDLK_END:         return 0xFF57;
      case SDLK_SELECT:      return 0xFF60;
      case SDLK_PRINTSCREEN: return 0xFF61;
      case SDLK_EXECUTE:     return 0xFF62;
      case SDLK_INSERT:      return 0xFF63;
      case SDLK_UNDO:        return 0xFF65;
      case SDLK_AGAIN:       return 0xFF66;
      case SDLK_APPLICATION: return 0xFF67;
      case SDLK_MENU:        return 0xFF67;
      case SDLK_FIND:        return 0xFF68;
      case SDLK_CANCEL:      return 0xFF69;
      case SDLK_HELP:        return 0xFF6A;
      case SDLK_PAUSE:       return 0xFF13;
      case SDLK_SCROLLLOCK:  return 0xFF14;
      case SDLK_SYSREQ:      return 0xFF15;
      case SDLK_TAB:         return shift ? 0xFE20 : 0;  /* ISO_Left_Tab */
      default:               return 0;
      }
}

static int is_modifier(SDL_Keycode k)
{
   switch (k) {
      case SDLK_LSHIFT: case SDLK_RSHIFT: case SDLK_LCTRL: case SDLK_RCTRL:
      case SDLK_LALT: case SDLK_RALT: case SDLK_LGUI: case SDLK_RGUI:
      case SDLK_CAPSLOCK: case SDLK_NUMLOCKCLEAR: case SDLK_MODE:
         return 1;
      default:
         return 0;
      }
}

static void base_event(struct usdl_event *ev, int type, struct usdlwin *uw,
                       Uint64 ts)
{
   memset(ev, 0, sizeof(*ev));
   ev->type = type;
   ev->owner = uw->owner;
   ev->time = (unsigned long)(ts / 1000000);
}

/*
 * Keys.  Characters normally arrive as text input (which knows about
 * the keyboard layout and dead keys); a key down only produces an event
 * here for keys that do not generate text: control characters, keys
 * pressed with Ctrl/Alt/Cmd, and the keys that have X11 keysyms.
 */
/*
 * Set when a key down with Alt held types a character of its own
 * (AltGr on Windows, Option on macOS): the text input event that
 * follows reports it, instead of a Meta key.
 */
static int alt_text;

/*
 * A key comes up as the character that it typed, whatever the modifiers
 * are by then.  typed[] has one more than the character of each key that is
 * down, or 0, and typing is the key that the next text input event is from.
 */
static int typed[SDL_SCANCODE_COUNT];
static SDL_Scancode typing;

/*
 * The character Alt chooses for key k, as held, when it chooses one
 * rather than acting as Meta, or 0.  On Windows that is AltGr (right Alt, which
 * Windows sends with a Ctrl); on macOS either Option key.  Elsewhere
 * AltGr is not reported as Alt, and the text input event is not held
 * back for it.
 */
static SDL_Keycode alt_types(SDL_KeyboardEvent *k)
{
#if defined(_WIN32) || defined(__APPLE__)
   SDL_Keymod lvl = k->mod & (SDL_KMOD_SHIFT | SDL_KMOD_CAPS);
   SDL_Keycode plain, alt;
#ifdef _WIN32
   if (!(k->mod & (SDL_KMOD_RALT | SDL_KMOD_MODE)) || (k->mod & SDL_KMOD_GUI))
      return 0;
#else                                   /* _WIN32 */
   if (!(k->mod & SDL_KMOD_ALT) || (k->mod & (SDL_KMOD_CTRL|SDL_KMOD_GUI)))
      return 0;
#endif                                  /* _WIN32 */
   plain = SDL_GetKeyFromScancode(k->scancode, lvl, false);
   alt = SDL_GetKeyFromScancode(k->scancode, lvl | SDL_KMOD_MODE, false);
   if (alt != plain && alt >= 0x20 && alt != 0x7F &&
       !(alt & SDLK_SCANCODE_MASK))
      return alt;
   return 0;
#else
   (void)k;
   return 0;
#endif
}

/*
 * Queue ev, the character ev->key that the key sc types.  A key that repeats
 * may type another one than before, which comes up then.
 */
static void push_typed(struct usdl_event *ev, SDL_Scancode sc)
{
   if (sc > SDL_SCANCODE_UNKNOWN && sc < SDL_SCANCODE_COUNT) {
      if (typed[sc] != 0 && typed[sc] != ev->key + 1) {
         struct usdl_event up = *ev;
         up.type = USDL_EV_KEYUP;
         up.key = typed[sc] - 1;
         push_event(&up);
         }
      typed[sc] = ev->key + 1;
      }
   push_event(ev);
}

/*
 * Do characters come as text input too?  Not in the phone window model
 * (see app_open_l()): key downs report them there.
 */
static int text_input(struct usdlwin *uw)
{
   return !onewin() || SDL_TextInputActive(uw->win);
}

static void key_event(SDL_KeyboardEvent *k, struct usdlwin *uw, int down)
{
   struct usdl_event ev;
   int mods = mods_of(k->mod), sym, ch = -1;
   SDL_Keycode shifted;
   float fx, fy;

   if (is_modifier(k->key)) return;
   if (down)
      alt_text = 0;
   typing = down ? k->scancode : SDL_SCANCODE_UNKNOWN;
   base_event(&ev, down ? USDL_EV_KEYDOWN : USDL_EV_KEYUP, uw, k->timestamp);
   ev.mods = mods;
   SDL_GetMouseState(&fx, &fy);
   in_window(uw, fx, fy, &ev.x, &ev.y);

   if (!down && k->scancode < SDL_SCANCODE_COUNT && typed[k->scancode] != 0) {
      ev.key = typed[k->scancode] - 1;
      typed[k->scancode] = 0;
      if (alt_types(k) != 0)            /* Alt chose the character */
         ev.mods &= ~(USDL_MOD_CTRL | USDL_MOD_META);
      ev.ischar = 1;
      push_event(&ev);
      return;
      }

   sym = keysym_of(k->key, mods & USDL_MOD_SHIFT, k->mod & SDL_KMOD_NUM);
   if (sym) {
      ev.key = sym;
      push_event(&ev);
      return;
      }

   switch (k->key) {
      case SDLK_RETURN: case SDLK_KP_ENTER: ch = '\r';   break;
      case SDLK_TAB:                        ch = '\t';   break;
      case SDLK_BACKSPACE:                  ch = '\b';   break;
      case SDLK_ESCAPE:                     ch = '\033'; break;
      case SDLK_AC_BACK:                /* a phone's back button */
         if (onewin()) ch = '\033';
         break;
      case SDLK_DELETE:                     ch = '\177'; break;
      default: break;
      }

   if (ch < 0 && (shifted = alt_types(k)) != 0) {
      if (down && text_input(uw)) {
         alt_text = 1;                  /* the text input event has it */
         return;
         }
      if (shifted > 0x10FFFF || (shifted >= 0x7F && shifted < 0xA0))
         return;                        /* no character */
      ev.key = (int)shifted;
      ev.mods = mods & ~(USDL_MOD_CTRL | USDL_MOD_META);
      ev.ischar = 1;
      push_event(&ev);
      return;
      }

   if (ch < 0) {
      /*
       * With key_event true SDL drops every modifier, so Shift would be
       * lost on Ctrl and Meta keys and on key releases; look the key up
       * with the modifiers that choose the character.  With Ctrl or Meta
       * on a non-Latin layout, use the Latin key SDL reports for the layout,
       * so that Ctrl-C is that on every keyboard.
       */
      shifted = SDL_GetKeyFromScancode(k->scancode, k->mod &
                   (SDL_KMOD_SHIFT | SDL_KMOD_CAPS | SDL_KMOD_MODE), false);
      if (!(shifted >= 0x20 && shifted < 0x7F) &&
          !(shifted >= 0xA0 &&
            shifted <= ((mods & (USDL_MOD_CTRL | USDL_MOD_META)) ?
                        0xFF : 0x10FFFF)))
         shifted = SDL_GetKeyFromScancode(k->scancode, k->mod, true);
      if (shifted >= 0x20 && shifted < 0x7F)
         ch = (int)shifted;
      else if (shifted >= 0xA0 && shifted <= 0x10FFFF)
         ch = (int)shifted;
      else
         return;                        /* nothing Unicon can report */
      if (down && !(mods & (USDL_MOD_CTRL | USDL_MOD_META)) &&
          text_input(uw))
         return;                        /* the text input event has it */
      if (mods & USDL_MOD_CTRL) {
         if (ch >= 'a' && ch <= 'z') ch &= 0x1F;
         else if (ch >= '@' && ch <= '_') ch &= 0x1F;
         else if (ch == ' ') ch = 0;
         }
      }
   ev.key = ch;
   ev.ischar = 1;
   if (down)
      push_typed(&ev, k->scancode);
   else
      push_event(&ev);
}

static void text_event(SDL_TextInputEvent *t, struct usdlwin *uw)
{
   struct usdl_event ev;
   unsigned char *s = (unsigned char *)t->text;
   SDL_Keymod m = SDL_GetModState();
   float fx, fy;

   /*
    * Ctrl/Alt/Cmd combinations were reported by the key down event,
    * unless Alt typed a character (see alt_types()).
    */
   if ((m & (SDL_KMOD_CTRL | SDL_KMOD_ALT | SDL_KMOD_GUI)) && !alt_text)
      return;
   base_event(&ev, USDL_EV_KEYDOWN, uw, t->timestamp);
   ev.mods = mods_of(m);
   if (alt_text)                        /* Alt chose the character */
      ev.mods &= ~(USDL_MOD_CTRL | USDL_MOD_META);
   alt_text = 0;
   ev.ischar = 1;
   SDL_GetMouseState(&fx, &fy);
   in_window(uw, fx, fy, &ev.x, &ev.y);
   while (*s) {
      int cp = *s++;                    /* SDL's text is UTF-8 */
      if (cp >= 0xC0) {
         cp &= (cp < 0xE0) ? 0x1F : (cp < 0xF0) ? 0x0F : 0x07;
         while ((*s & 0xC0) == 0x80)
            cp = (cp << 6) | (*s++ & 0x3F);
         }
      ev.key = cp;
      if (*s != '\0')                   /* more than one, of no one key */
         typing = SDL_SCANCODE_UNKNOWN;
      push_typed(&ev, typing);
      }
   typing = SDL_SCANCODE_UNKNOWN;
}

/*
 * ------------------------------------------------------------------
 * Windows in the one window
 * ------------------------------------------------------------------
 *
 * In the phone window model a window that is opened while another is on
 * the screen is shown in the one window, in front of Unicon's first
 * window: a frame with a title bar, by which it can be moved, and a box
 * that closes it.  Positions are in Unicon pixels from the corner of the
 * first window.  A window that does not fit is drawn smaller where the one
 * window has the size of the screen, and elsewhere the one window grows.
 *
 * They are in the list inners, back to front, and the first window is
 * behind them all.  The keys go to keywin, or to the first window if that
 * is NULL.
 */
#define EDGE 2                          /* of a frame, in Unicon pixels */
#define GRIP 12                         /* the corner that resizes */

enum { P_IN, P_BAR, P_CLOSE, P_GRIP, P_EDGE };  /* the parts of a window */

static struct usdlwin *keywin;
static struct usdlwin *grabwin;         /* a button went down in it */
static int grabbed;                     /* the buttons that are down */
static struct usdlwin *heldwin;         /* its frame is held, by heldpart */
static int heldpart;
static float heldx, heldy;              /* from its corner to the pointer */

/* the height of a title bar: large enough for a finger */
static int bar_height(void)
{
   static int high;

   if (high == 0) {
      high = dpi_l(appuw) / 5;
      if (high < 22) high = 22;
      }
   return high;
}

static int inner_visible(struct usdlwin *uw)
{
   return uw->owner != NULL && uw->state == USDL_STATE_NORMAL;
}

/* the size of a window's frame, before it is drawn smaller */
static void inner_frame(struct usdlwin *uw, int *w, int *h)
{
   *w = uw->w + (uw->plain ? 0 : 2 * EDGE);
   *h = uw->h + (uw->plain ? 0 : bar_height() + EDGE);
}

/* the corner of the window itself, inside the frame */
static void inner_corner(struct usdlwin *uw, float *x, float *y)
{
   *x = (float)uw->x + (uw->plain ? 0 : EDGE * uw->fit);
   *y = (float)uw->y + (uw->plain ? 0 : bar_height() * uw->fit);
}

/*
 * in_window(uw, x, y, ux, uy) - a position in uw's system window as SDL's
 * events have it, in uw's Unicon pixels.
 */
static void in_window(struct usdlwin *uw, float x, float y, int *ux, int *uy)
{
   float left, top;

   if (!uw->inner) {
      to_unicon(x, y, ux, uy);
      return;
      }
   inner_corner(uw, &left, &top);
   *ux = (int)SDL_floorf(((x - appx) / winunit - left) / uw->fit);
   *uy = (int)SDL_floorf(((y - appy) / winunit - top) / uw->fit);
}

/*
 * app_room_l(w, h) - the Unicon pixels there are for windows, from the
 * corner of the first one.
 */
static void app_room_l(int *w, int *h)
{
   if (appgrown) {
      SDL_GetWindowSize(appuw->win, w, h);
      *w = (*w - appx) / winunit;
      *h = (*h - appy) / winunit;
      }
   else
      app_size_l(w, h);
}

/* does the one window have the size of the screen? */
static int app_big(void)
{
#ifdef PhoneSystem
   return 1;
#else                                   /* PhoneSystem */
   return appuw->full;
#endif                                  /* PhoneSystem */
}

/*
 * app_fit_l() - the one window or a window in it has another size or
 * place: let everything fit.
 */
static void app_fit_l(void)
{
   struct usdlwin *uw;
   int w, h, fw, fh;

   appdirty = 1;
   if (app_big()) {
      app_size_l(&w, &h);
      for (uw = inners; uw != NULL; uw = uw->over) {
         inner_frame(uw, &fw, &fh);
         uw->fit = 1;
         if (fw > w) uw->fit = (float)w / fw;
         if (fh * uw->fit > h) uw->fit = (float)h / fh;
         if (uw->x + fw * uw->fit > w) uw->x = (int)(w - fw * uw->fit);
         if (uw->y + fh * uw->fit > h) uw->y = (int)(h - fh * uw->fit);
         if (uw->x < 0) uw->x = 0;
         if (uw->y < 0) uw->y = 0;
         }
      return;
      }
   if (!appgrown)
      SDL_GetWindowSize(appuw->win, &appw, &apph);
   w = appw;
   h = apph;
   for (uw = inners; uw != NULL; uw = uw->over) {
      uw->fit = 1;
      if (!inner_visible(uw)) continue;
      inner_frame(uw, &fw, &fh);
      fw = (uw->x + fw) * winunit + appx;
      fh = (uw->y + fh) * winunit + appy;
      if (fw > w) w = fw;
      if (fh > h) h = fh;
      }
   if (appgrown || w != appw || h != apph) {
      appgrown = (w != appw || h != apph);
      askedw = w;
      askedh = h;
      SDL_SetWindowSize(appuw->win, w, h);
      if (!offmain()) SDL_SyncWindow(appuw->win);
      }
}

/*
 * Put uw where pos asks for, which counts from where the first window is.
 */
static void inner_place_l(struct usdlwin *uw, int x, int y)
{
   int left, top;

   get_position_l(appuw, &left, &top);
   uw->x = (x > left) ? x - left : 0;
   uw->y = (y > top) ? y - top : 0;
   app_fit_l();
}

static void focus_event(struct usdlwin *uw, int on)
{
   struct usdl_event ev;

   if (uw == NULL || uw->owner == NULL) return;
   base_event(&ev, USDL_EV_FOCUS, uw, SDL_GetTicksNS());
   ev.key = on;
   push_event(&ev);
   uw->barold = appdirty = 1;
}

/* the keys go to uw from now on; NULL is the first window */
static void give_keys(struct usdlwin *uw)
{
   struct usdlwin *old = keywin;

   if (uw == old) return;
   keywin = uw;
   focus_event(old ? old : appuw, 0);
   focus_event(uw ? uw : appuw, 1);
}

static void inner_unlink(struct usdlwin *uw)
{
   struct usdlwin **pp;

   for (pp = &inners; *pp; pp = &(*pp)->over)
      if (*pp == uw) {
         *pp = uw->over;
         break;
         }
   uw->over = NULL;
}

static void inner_raise_l(struct usdlwin *uw)
{
   struct usdlwin **pp;

   if (uw->over != NULL) {
      inner_unlink(uw);
      for (pp = &inners; *pp; pp = &(*pp)->over)
         ;
      *pp = uw;
      appdirty = 1;
      }
   if (inner_visible(uw))
      give_keys(uw);
}

/* uw is not to be seen any more: nothing is under way in it */
static void inner_leave(struct usdlwin *uw)
{
   struct usdlwin *w, *next = NULL;

   if (hoverwin == uw) hoverwin = NULL;
   if (grabwin == uw) grabwin = NULL;
   if (heldwin == uw) heldwin = NULL;
   if (keywin == uw || (uw == appuw && keywin == NULL)) {
      for (w = inners; w != NULL; w = w->over)
         if (w != uw && inner_visible(w))
            next = w;
      give_keys(next);
      }
}

/* the system's window is there while one of those in it is */
static void app_shown_l(void)
{
   struct usdlwin *w;
   int any = (appuw->owner != NULL && appuw->state != USDL_STATE_HIDDEN);

   for (w = inners; w != NULL; w = w->over)
      any |= inner_visible(w);
   if (any)
      SDL_ShowWindow(appuw->win);
   else
      SDL_HideWindow(appuw->win);
}

/*
 * Show or hide the first window or one in it.
 */
static void app_state_l(struct usdlwin *uw, int state)
{
   uw->state = state;
   uw->redraw = 1;
   if (uw->inner) {
      if (state == USDL_STATE_NORMAL)
         inner_raise_l(uw);
      else
         inner_leave(uw);
      app_fit_l();
      }
   else if (inners != NULL) {
      if (state == USDL_STATE_HIDDEN)
         inner_leave(uw);
      appdirty = 1;
      }
   app_shown_l();
}

/*
 * app_soon_l() - whether the one window is about to be shown anyway: a
 * program that gave its 3D windows new frames when it was shown last, just
 * now, is likely to do so again.  What else changes meanwhile is shown with
 * those frames, for each showing waits for the display.
 */
static int app_soon_l(void)
{
   struct usdlwin *uw;

   if (SDL_GetTicks() - appshown >= 50) return 0;
   for (uw = windows; uw != NULL; uw = uw->next)
      if (uw->wasframed && uw->owner != NULL &&
          (uw->inner ? inner_visible(uw) : uw->state == USDL_STATE_NORMAL))
         return 1;
   return 0;
}

/* show what changed among the windows in the one window */
static void app_flush_l(void)
{
   if (!appdirty || appuw == NULL) return;
#if defined(Graphics3D) && HAVE_LIBGL
   app_compose_l();
#endif                                  /* Graphics3D && HAVE_LIBGL */
}

/*
 * The window at a position in the one window, and the part of it that is
 * there; NULL if there is none.
 */
static struct usdlwin *window_at(float x, float y, int *part)
{
   struct usdlwin *uw, *at = NULL;
   int ux, uy, w, h, high;

   *part = P_IN;
   for (uw = inners; uw != NULL; uw = uw->over) {
      if (!inner_visible(uw)) continue;
      in_window(uw, x, y, &ux, &uy);
      high = uw->plain ? 0 : bar_height();
      w = uw->plain ? 0 : EDGE;
      if (ux < -w || ux >= uw->w + w || uy < -high || uy >= uw->h + w)
         continue;
      at = uw;
      if (uy < 0 && ux >= uw->w - high)
         *part = P_CLOSE;
      else if (uy < 0)
         *part = P_BAR;
      else if (uw->resizable && !uw->plain &&
               ux + uy >= uw->w + uw->h - GRIP)
         *part = P_GRIP;
      else if (ux < 0 || ux >= uw->w || uy >= uw->h)
         *part = P_EDGE;
      else
         *part = P_IN;
      }
   if (at == NULL && appuw->owner != NULL &&
       appuw->state != USDL_STATE_HIDDEN) {
      to_unicon(x, y, &ux, &uy);
      app_size_l(&w, &h);
      if (!appgrown || (ux < w && uy < h))
         at = appuw;
      }
   return at;
}

/*
 * The pointer, which holds uw by its frame, is at a position: move uw, or
 * give it another size.
 */
static void inner_drag(struct usdlwin *uw, float x, float y, Uint64 ts)
{
   struct usdl_event ev;
   float gx = (x - appx) / winunit - heldx, gy = (y - appy) / winunit - heldy;
   int w, h;

   if (heldpart == P_GRIP) {
      w = (int)((gx - uw->x) / uw->fit);
      h = (int)((gy - uw->y) / uw->fit);
      if (w < 32) w = 32;
      if (h < 16) h = 16;
      if (w == uw->w && h == uw->h) return;
      uw->w = w;
      uw->h = h;
      uw->barold = 1;
      base_event(&ev, USDL_EV_RESIZE, uw, ts);
      ev.w = w;
      ev.h = h;
      }
   else {
      app_room_l(&w, &h);
      /* a part of the title bar stays in reach */
      if (gx > w - 2 * bar_height()) gx = (float)(w - 2 * bar_height());
      if (gy > h - bar_height()) gy = (float)(h - bar_height());
      if (gx < 0) gx = 0;
      if (gy < 0) gy = 0;
      uw->x = (int)gx;
      uw->y = (int)gy;
      base_event(&ev, USDL_EV_MOVE, uw, ts);
      get_position_l(uw, &ev.x, &ev.y);
      }
   push_event(&ev);
   appdirty = 1;
}

/*
 * The window that a mouse event of a system window at (x,y) is for, or
 * NULL if it is for none, or for a frame.  A window that a button went down
 * in has the mouse until all are up.
 */
static struct usdlwin *mouse_window_l(SDL_Event *e, SDL_WindowID id,
                                      float x, float y)
{
   struct usdl_event ev;
   struct usdlwin *uw = lookup(id);
   int part, b;

   if (appuw == NULL || SDL_GetWindowFromID(id) != appuw->win)
      return uw;

   b = (e->type == SDL_EVENT_MOUSE_BUTTON_DOWN ||
        e->type == SDL_EVENT_MOUSE_BUTTON_UP) ? 1 << e->button.button : 0;
   if (inners == NULL && e->type != SDL_EVENT_MOUSE_BUTTON_UP) {
      /* others may open before the button is up */
      if (e->type == SDL_EVENT_MOUSE_BUTTON_DOWN) {
         grabbed = (grabwin != NULL) ? grabbed | b : b;
         grabwin = uw;
         }
      return uw;
      }
   if (heldwin != NULL) {
      if (heldpart != P_CLOSE)
         inner_drag(heldwin, x, y, e->common.timestamp);
      if (e->type != SDL_EVENT_MOUSE_BUTTON_UP || e->button.button != 1)
         return NULL;
      if (heldpart == P_CLOSE && window_at(x, y, &part) == heldwin &&
          part == P_CLOSE) {
         base_event(&ev, USDL_EV_CLOSE, heldwin, e->button.timestamp);
         push_event(&ev);
         }
      else if (heldpart != P_CLOSE)
         app_fit_l();
      heldwin = NULL;
      return NULL;
      }
   if (e->type == SDL_EVENT_MOUSE_BUTTON_UP) {
      /* the window that it went down in may be closed */
      if (grabwin != NULL || (grabbed & b) || inners != NULL)
         uw = grabwin;
      grabbed &= ~b;
      if (grabbed == 0)
         grabwin = NULL;
      return uw;
      }
   if (grabwin != NULL) {
      grabbed |= b;
      return grabwin;
      }

   uw = window_at(x, y, &part);
   if (e->type == SDL_EVENT_MOUSE_BUTTON_DOWN && uw != NULL) {
      if (uw->inner)
         inner_raise_l(uw);
      else
         give_keys(NULL);
      if (part == P_IN) {
         grabwin = uw;
         grabbed = b;
         }
      else if (part != P_EDGE && e->button.button == 1) {
         heldwin = uw;
         heldpart = part;
         heldx = (x - appx) / winunit - uw->x;
         heldy = (y - appy) / winunit - uw->y;
         if (part == P_GRIP) {
            heldx -= uw->w * uw->fit;
            heldy -= uw->h * uw->fit;
            }
         }
      }
   if (uw != NULL && (part != P_IN || uw != hoverwin)) {
      hoverwin = (part == P_IN) ? uw : NULL;
      install_cursor((part == P_IN) ? uw->cursor : (part == P_GRIP) ?
                     USDL_CURSOR_NWSE : USDL_CURSOR_ARROW);
      }
   return (part == P_IN) ? uw : NULL;
}

/* the window that a finger went down in */
static struct usdlwin *finger_window_l(SDL_TouchFingerEvent *f)
{
   struct usdlwin *uw = lookup(f->windowID);
   int w, h, part;

   if (inners == NULL || SDL_GetWindowFromID(f->windowID) != appuw->win)
      return uw;
   SDL_GetWindowSize(appuw->win, &w, &h);
   uw = window_at(f->x * (float)w, f->y * (float)h, &part);
   return (part == P_IN) ? uw : NULL;
}

/* the window that the keys of a system window are for */
static struct usdlwin *key_window_l(SDL_WindowID id)
{
   if (keywin != NULL && SDL_GetWindowFromID(id) == appuw->win)
      return keywin;
   return lookup(id);
}

/*
 * Fingers.  SDL names a finger by its touch device and an id that mean
 * nothing to a program.  Here each finger that is down has a number from
 * 1, the lowest one free, and belongs to the window it went down in.
 */
static struct {
   struct usdlwin *win;                 /* NULL: the number is free */
   SDL_TouchID touch;
   SDL_FingerID id;
   int x, y;                            /* where it was last */
   } fingers[USDL_FINGERS];

/*
 * A finger's position, which SDL gives as 0..1 of the window, in the
 * window's Unicon pixels.
 */
static void finger_pos(struct usdlwin *uw, float fx, float fy, int *x, int *y)
{
   int w = 1, h = 1;
   SDL_GetWindowSize(uw->win, &w, &h);
   in_window(uw, fx * (float)w, fy * (float)h, x, y);
   get_size_l(uw, &w, &h);
   if (*x > w - 1) *x = w - 1;
   if (*y > h - 1) *y = h - 1;
   if (*x < 0) *x = 0;
   if (*y < 0) *y = 0;
}

/*
 * Queue the release of finger number n + 1 as taken away by the system.
 */
static void cancel_finger(int n, Uint64 ts)
{
   struct usdl_event ev;
   struct usdlwin *uw = fingers[n].win;

   fingers[n].win = NULL;
   if (uw == NULL || uw->owner == NULL) return;
   base_event(&ev, USDL_EV_FUP, uw, ts);
   ev.finger = n + 1;
   ev.cancel = 1;
   ev.x = fingers[n].x;
   ev.y = fingers[n].y;
   push_event(&ev);
}

/*
 * The fingers that are down in a system's window, or in every one if id is
 * 0, are taken away: the window lost the input focus or the application
 * left the foreground.
 */
static void cancel_fingers(SDL_WindowID id, Uint64 ts)
{
   int n;
   for (n = 0; n < USDL_FINGERS; n++)
      if (fingers[n].win != NULL &&
          (id == 0 || SDL_GetWindowID(fingers[n].win->win) == id))
         cancel_finger(n, ts);
}

/*
 * The fingers that are down in a window which is being closed belong to no
 * window until they go down again.  The one window of a phone may be another
 * of the program's windows next.
 */
static void forget_fingers(struct usdlwin *uw)
{
   int n;
   for (n = 0; n < USDL_FINGERS; n++)
      if (fingers[n].win == uw)
         fingers[n].win = NULL;
}

static void finger_event(SDL_TouchFingerEvent *f)
{
   struct usdl_event ev;
   struct usdlwin *uw;
   int n, type;

   /* a mouse that SDL also reports as a finger arrives as the mouse */
   if (f->touchID == SDL_MOUSE_TOUCHID) return;
   for (n = 0; n < USDL_FINGERS; n++)
      if (fingers[n].win != NULL && fingers[n].touch == f->touchID &&
          fingers[n].id == f->fingerID)
         break;
   if (f->type == SDL_EVENT_FINGER_DOWN) {
      if (n < USDL_FINGERS)               /* its release never came */
         cancel_finger(n, f->timestamp);
      if ((uw = finger_window_l(f)) == NULL) return;
      for (n = 0; n < USDL_FINGERS && fingers[n].win != NULL; n++)
         ;
      if (n == USDL_FINGERS) return;
      fingers[n].win = uw;
      fingers[n].touch = f->touchID;
      fingers[n].id = f->fingerID;
      type = USDL_EV_FDOWN;
      }
   else if (n == USDL_FINGERS)
      return;
   else if (f->type == SDL_EVENT_FINGER_CANCELED) {
      cancel_finger(n, f->timestamp);
      return;
      }
   else
      type = (f->type == SDL_EVENT_FINGER_UP) ? USDL_EV_FUP : USDL_EV_FMOTION;

   uw = fingers[n].win;
   if (type == USDL_EV_FUP || uw->owner == NULL)
      fingers[n].win = NULL;
   if (uw->owner == NULL) return;
   base_event(&ev, type, uw, f->timestamp);
   ev.finger = n + 1;
   finger_pos(uw, f->x, f->y, &ev.x, &ev.y);
   fingers[n].x = ev.x;
   fingers[n].y = ev.y;
   ev.mods = mods_of(SDL_GetModState());
   push_event(&ev);
}

/*
 * Translate one SDL event, queueing zero or more Unicon-level events.
 */
static void translate(SDL_Event *e)
{
   struct usdl_event ev;
   struct usdlwin *uw;

   switch (e->type) {
   case SDL_EVENT_QUIT:
      /* e.g. Cmd-Q on macOS: ask every window to close */
      for (uw = windows; uw != NULL; uw = uw->next)
         if (uw->owner != NULL) {
            base_event(&ev, USDL_EV_CLOSE, uw, e->common.timestamp);
            push_event(&ev);
            }
      return;
   case SDL_EVENT_KEY_DOWN:
   case SDL_EVENT_KEY_UP:
      if ((uw = key_window_l(e->key.windowID)) == NULL) return;
      key_event(&e->key, uw, e->type == SDL_EVENT_KEY_DOWN);
      return;
   case SDL_EVENT_TEXT_INPUT:
      if ((uw = key_window_l(e->text.windowID)) == NULL) return;
      text_event(&e->text, uw);
      return;
   case SDL_EVENT_MOUSE_BUTTON_DOWN:
   case SDL_EVENT_MOUSE_BUTTON_UP:
      if (e->button.button < 1 || e->button.button > 3) return;
      if ((uw = mouse_window_l(e, e->button.windowID, e->button.x,
                               e->button.y)) == NULL) return;
      base_event(&ev, e->type == SDL_EVENT_MOUSE_BUTTON_DOWN ?
                 USDL_EV_BDOWN : USDL_EV_BUP, uw, e->button.timestamp);
      ev.button = e->button.button;
      in_window(uw, e->button.x, e->button.y, &ev.x, &ev.y);
      ev.touch = (e->button.which == SDL_TOUCH_MOUSEID ||
                  e->button.which == SDL_PEN_MOUSEID);
      ev.mods = mods_of(SDL_GetModState());
      push_event(&ev);
      return;
   case SDL_EVENT_MOUSE_MOTION:
      if ((uw = mouse_window_l(e, e->motion.windowID, e->motion.x,
                               e->motion.y)) == NULL) return;
      base_event(&ev, USDL_EV_MOTION, uw, e->motion.timestamp);
      in_window(uw, e->motion.x, e->motion.y, &ev.x, &ev.y);
      ev.buttons = (int)(e->motion.state & 7);
      ev.touch = (e->motion.which == SDL_TOUCH_MOUSEID ||
                  e->motion.which == SDL_PEN_MOUSEID);
      ev.mods = mods_of(SDL_GetModState());
      push_event(&ev);
      return;
   case SDL_EVENT_MOUSE_WHEEL: {
      float dy;
      if ((uw = mouse_window_l(e, e->wheel.windowID, e->wheel.mouse_x,
                               e->wheel.mouse_y)) == NULL) return;
      dy = e->wheel.y;
      if (e->wheel.direction == SDL_MOUSEWHEEL_FLIPPED) dy = -dy;
      uw->wheel += dy;
      while (uw->wheel >= 1.0f || uw->wheel <= -1.0f) {
         base_event(&ev, USDL_EV_WHEEL, uw, e->wheel.timestamp);
         ev.wheel = (uw->wheel > 0) ? 1 : -1;
         uw->wheel -= (float)ev.wheel;
         in_window(uw, e->wheel.mouse_x, e->wheel.mouse_y, &ev.x, &ev.y);
         ev.mods = mods_of(SDL_GetModState());
         push_event(&ev);
         }
      return;
      }
   case SDL_EVENT_WINDOW_RESIZED:
   case SDL_EVENT_WINDOW_SAFE_AREA_CHANGED:
   case SDL_EVENT_WINDOW_DISPLAY_SCALE_CHANGED:
      if (inners != NULL && SDL_GetWindowFromID(e->window.windowID) ==
          appuw->win) {
         if (appgrown && e->type == SDL_EVENT_WINDOW_RESIZED &&
             (e->window.data1 > askedw || e->window.data2 > askedh) &&
             e->window.data1 >= askedw && e->window.data2 >= askedh) {
            /* the user made it larger still */
            appw = e->window.data1;
            apph = e->window.data2;
            }
         if (appuw->owner == NULL) {    /* closed: only the others are there */
            app_metrics_l();
            app_fit_l();
            }
         else if (appgrown)
            app_fit_l();
         }
      if ((uw = lookup(e->window.windowID)) == NULL) return;
      if (uw != appuw && e->type != SDL_EVENT_WINDOW_RESIZED) return;
      uw->redraw = 1;
      base_event(&ev, USDL_EV_RESIZE, uw, e->window.timestamp);
      ev.w = e->window.data1;
      ev.h = e->window.data2;
      if (uw == appuw) {                /* Unicon's part of it */
         SDL_Rect safe = appsafe;
         app_metrics_l();
         app_size_l(&ev.w, &ev.h);
         ev.safe = !SDL_RectsEqual(&safe, &appsafe);
         if (inners != NULL && !appgrown)
            app_fit_l();
         }
      push_event(&ev);
      return;
   case SDL_EVENT_WINDOW_MOVED:
#ifdef GraphicsGLES
      return;
#endif                                  /* GraphicsGLES */
      if ((uw = lookup(e->window.windowID)) == NULL) return;
      base_event(&ev, USDL_EV_MOVE, uw, e->window.timestamp);
      {
      int l, t;
      frame_offset(uw, &l, &t);
      ev.x = e->window.data1 - l;
      ev.y = e->window.data2 - t;
      }
      push_event(&ev);
      return;
   case SDL_EVENT_WINDOW_CLOSE_REQUESTED:
      if ((uw = lookup(e->window.windowID)) == NULL &&
          (uw = key_window_l(e->window.windowID)) == NULL) return;
      base_event(&ev, USDL_EV_CLOSE, uw, e->window.timestamp);
      push_event(&ev);
      return;
   case SDL_EVENT_WINDOW_EXPOSED:
   case SDL_EVENT_WINDOW_PIXEL_SIZE_CHANGED:
      if (inners != NULL)
         appdirty = 1;
      if ((uw = lookup(e->window.windowID)) == NULL) return;
      uw->redraw = 1;
      base_event(&ev, USDL_EV_EXPOSE, uw, e->window.timestamp);
      push_event(&ev);
      return;
   case SDL_EVENT_WINDOW_SHOWN:
   case SDL_EVENT_WINDOW_HIDDEN:
   case SDL_EVENT_WINDOW_MINIMIZED:
   case SDL_EVENT_WINDOW_MAXIMIZED:
   case SDL_EVENT_WINDOW_RESTORED:
      if ((uw = lookup(e->window.windowID)) == NULL) return;
      uw->redraw = 1;
      base_event(&ev, USDL_EV_STATE, uw, e->window.timestamp);
      push_event(&ev);
      return;
   case SDL_EVENT_WINDOW_FOCUS_GAINED:
   case SDL_EVENT_WINDOW_FOCUS_LOST:
      if (e->type == SDL_EVENT_WINDOW_FOCUS_LOST)
         cancel_fingers(e->window.windowID, e->window.timestamp);
      if ((uw = key_window_l(e->window.windowID)) == NULL) return;
      base_event(&ev, USDL_EV_FOCUS, uw, e->window.timestamp);
      ev.key = (e->type == SDL_EVENT_WINDOW_FOCUS_GAINED);
      push_event(&ev);
      return;
   case SDL_EVENT_WINDOW_MOUSE_ENTER:
      if ((uw = lookup(e->window.windowID)) == NULL) return;
      if (hoverwin != NULL) uw = hoverwin;
      install_cursor(uw->cursor);
      return;
   case SDL_EVENT_FINGER_DOWN:
   case SDL_EVENT_FINGER_MOTION:
   case SDL_EVENT_FINGER_UP:
   case SDL_EVENT_FINGER_CANCELED:
      finger_event(&e->tfinger);
      return;
   case SDL_EVENT_WILL_ENTER_BACKGROUND:
   case SDL_EVENT_DID_ENTER_BACKGROUND:
      cancel_fingers(0, e->common.timestamp);
      return;
   default:
      return;
      }
}

/*
 * Return the next translated event without blocking; 0 if none, or if the
 * program is in the background: see usdl_background().
 */
static int poll_l(struct usdl_event *ev)
{
   SDL_Event e;
   if (!sdl_ready || offmain()) return 0;
   for (;;) {
#if defined(Graphics3D) && HAVE_LIBGL
      if (glbackground && !glquit) return 0;
      background_wait_l();
#endif                                  /* Graphics3D && HAVE_LIBGL */
      while (pop_event(ev))
         if (ev->type != USDL_EV_NONE) return 1;
      if (!SDL_PollEvent(&e)) {
#if defined(Graphics3D) && HAVE_LIBGL
         if (glbackground && !glquit) return 0;
#endif                                  /* Graphics3D && HAVE_LIBGL */
         if (!app_soon_l())
            app_flush_l();
         return 0;
         }
      translate(&e);
      }
}

#if defined(Graphics3D) && HAVE_LIBGL
/*
 * If the program went to the background (app_watch()), handle events,
 * and nothing else, until it is back or is to end.  Other threads may
 * run meanwhile.  If the context was lost, go on with the new one before
 * any event is given to the program, which may draw then.
 */
static void background_wait_l(void)
{
   SDL_Event e;
   struct usdl_event ev;
   int got;

   while (glbackground && !glquit) {
      UNLOCK();
      got = SDL_WaitEventTimeout(&e, 100);
      LOCK();
      if (got)
         translate(&e);
      }
   if (gllost)
      gl_reset_l();
   else if (!gllosing || !gl_lose_l())
      return;
   /* tells the runtime, which then asks usdl_gl_generation() */
   base_event(&ev, USDL_EV_EXPOSE, appuw, SDL_GetTicksNS());
   push_event(&ev);
}
#endif                                  /* Graphics3D && HAVE_LIBGL */

/*
 * Whether the program is in the background, where it must not draw and
 * gets no events; the main thread then calls usdl_foreground(), which
 * returns when the program is back.  Other threads go on.
 */
int usdl_background(void)
{
   int r = 0;
   if (!sdl_ready || offmain()) return 0;
#if defined(Graphics3D) && HAVE_LIBGL
   LOCK();
   r = (glbackground && !glquit);
   UNLOCK();
#endif                                  /* Graphics3D && HAVE_LIBGL */
   return r;
}

void usdl_foreground(void)
{
#if defined(Graphics3D) && HAVE_LIBGL
   LOCK();
   background_wait_l();
   UNLOCK();
#endif                                  /* Graphics3D && HAVE_LIBGL */
}

/*
 * Wait up to timeout_ms (forever if negative) for an event.
 */
int usdl_wait(struct usdl_event *ev, int timeout_ms)
{
   SDL_Event e;
   Uint64 deadline = SDL_GetTicks() + (timeout_ms < 0 ? 0 : timeout_ms);
   int got;
   if (!sdl_ready) return 0;
   if (offmain()) {                     /* the main thread gets events */
      SDL_Delay((timeout_ms < 0 || timeout_ms > 10) ? 10 : timeout_ms);
      return 0;
      }
   LOCK();
   for (;;) {
      Sint32 left;
#if defined(Graphics3D) && HAVE_LIBGL
      background_wait_l();
#endif                                  /* Graphics3D && HAVE_LIBGL */
      while (pop_event(ev))
         if (ev->type != USDL_EV_NONE) {
            UNLOCK();
            return 1;
            }
      if (timeout_ms < 0)
         left = -1;
      else {
         Uint64 now = SDL_GetTicks();
         if (now >= deadline) {
            UNLOCK();
            return 0;
            }
         left = (Sint32)(deadline - now);
         }
      if (appdirty && !SDL_PollEvent(NULL) &&
          (timeout_ms < 0 || timeout_ms >= 50 || !app_soon_l()))
         app_flush_l();
      /* other threads may draw while this one waits */
      UNLOCK();
      got = SDL_WaitEventTimeout(&e, left);
      LOCK();
      if (!got) {
         if (timeout_ms >= 0) {
            UNLOCK();
            return 0;
            }
         continue;
         }
      translate(&e);
      }
}

#if defined(Graphics3D) && HAVE_LIBGL
/*
 * ------------------------------------------------------------------
 * OpenGL for 3D windows
 * ------------------------------------------------------------------
 *
 * Each 3D window has its own OpenGL context, which renders into a
 * framebuffer object the size of the window.  A finished frame is read
 * back into the window's canvas and shown like 2D drawing, so 3D windows,
 * hidden 3D windows and 3D subwindows can all work the same way, and Pixel(),
 * WriteImage() and CopyArea() see what was drawn.  The contexts are made
 * against one hidden window and share their textures.
 *
 * An on-screen 3D window is an OpenGL window (see open_l), and its
 * context is current on it.  A finished frame is copied straight to the
 * window (gl_swap_l), and read back into the canvas only when something
 * needs the canvas: until then the frame is stale.  The canvas, with 2D
 * drawing over the frame or subwindows, is shown with a context of its
 * own, glshow, on the main thread: it is uploaded to a texture and
 * copied to the window.  Frames are read with glread, which stays on
 * glwin, so any thread may use it under the lock (macOS moves a context
 * between views only on the main thread).
 *
 * A window with 3D subwindows becomes an OpenGL window at the first frame
 * of one (gl_convert_l).  The frame stays where it is, stale as above, and
 * whenever the window is shown it is copied over the canvas, at its place
 * (struct usdlpane).
 *
 * The contexts are OpenGL ES 3.0 ones on phones, and anywhere with
 * UNICON_GLES=1 (usdl_gl_es()); everything else here is the same for
 * both, but for the formats that pixels are uploaded and read in.
 */
#ifdef GraphicsGLES
#ifdef __APPLE__
#include <OpenGLES/ES3/gl.h>
#else                                   /* __APPLE__ */
#include <GLES3/gl3.h>
#endif                                  /* __APPLE__ */
#else                                   /* GraphicsGLES */
#include <SDL3/SDL_opengl.h>
#endif                                  /* GraphicsGLES */

#ifndef GL_BGRA
#define GL_BGRA 0x80E1
#endif                                  /* GL_BGRA */
#ifndef GL_UNSIGNED_INT_8_8_8_8_REV
#define GL_UNSIGNED_INT_8_8_8_8_REV 0x8367
#endif                                  /* GL_UNSIGNED_INT_8_8_8_8_REV */

struct usdlgl {
   SDL_GLContext ctx;
   GLuint fbo, color, depth;            /* framebuffer and its storage */
   int w, h;
   unsigned int *buf;                   /* read-back buffer */
   struct usdlwin *uw;                  /* its OpenGL window, if any */
   int stale;                           /* the canvas lags the frame */
   struct usdlgl *next;                 /* in glcanvases */
   };

static SDL_GLContext glroot;            /* never deleted; others share it */
static SDL_GLContext glshow;            /* shows canvases; shares too */
static GLuint glshowfbo;                /* glshow's framebuffer */
static SDL_GLContext glread;            /* reads frames, on glwin only */
static GLuint glreadfbo;                /* glread's framebuffer */

/*
 * The core profile versions to ask for (config.h).  The root context
 * gets the first one there is, and the window contexts, which share
 * with it, the same.
 */
static int glversions[][2] = { U3D_COREVERSIONS };
#define NGLVERSIONS ((int)(sizeof(glversions) / sizeof(glversions[0])))
static int glversion;                   /* index of the root's version */

/*
 * usdl_gl_es() - are 3D windows drawn with OpenGL ES?
 */
int usdl_gl_es(void)
{
#ifdef GraphicsGLES
   return 1;
#else                                   /* GraphicsGLES */
   static int es = -1;
   char *e;

   if (es < 0) {
      e = getenv("UNICON_GLES");
      es = (e != NULL && *e != '\0' && *e != '0');
      }
   return es;
#endif                                  /* GraphicsGLES */
}

/*
 * How the pixels of a canvas, 0xAARRGGBB, go to OpenGL and come back.
 * OpenGL ES has them as bytes in that order only with two extensions,
 * and only where the first byte of a pixel in memory is its blue;
 * without, they go as RGBA, and red and blue change places on the way.
 */
static GLenum glupfmt = GL_BGRA, gluptype = GL_UNSIGNED_INT_8_8_8_8_REV;
static GLint glupint = GL_RGBA8;        /* the texture of a canvas */
static GLenum glreadfmt = GL_BGRA, glreadtype = GL_UNSIGNED_INT_8_8_8_8_REV;

/* is name among the extensions of the current context? */
static int glextension(const char *name)
{
   const char *s = (const char *)glGetString(GL_EXTENSIONS);
   size_t n = strlen(name);

   while (s != NULL && (s = strstr(s, name)) != NULL) {
      if (s[n] == ' ' || s[n] == '\0')
         return 1;
      s += n;
      }
   return 0;
}

/*
 * n pixels of a canvas as the bytes R, G, B, A, or back: to is given
 * as from to change them in place.
 */
static void glrgba(unsigned int *to, const unsigned int *from, size_t n,
                   int back)
{
   size_t i;
   unsigned int p;
   unsigned char *b;

   if (back)
      for (i = 0; i < n; i++) {
         b = (unsigned char *)&from[i];
         to[i] = ((unsigned int)b[3] << 24) | ((unsigned int)b[0] << 16) |
                 ((unsigned int)b[1] << 8) | b[2];
         }
   else
      for (i = 0; i < n; i++) {
         p = from[i];
         b = (unsigned char *)&to[i];
         b[0] = (unsigned char)(p >> 16);
         b[1] = (unsigned char)(p >> 8);
         b[2] = (unsigned char)p;
         b[3] = (unsigned char)(p >> 24);
         }
}

/* the window g's context is made current on */
static SDL_Window *gl_target(struct usdlgl *g)
{
   return (g->uw && !offmain()) ? g->uw->win : glwin;
}

/*
 * Framebuffer object functions, looked up by name.  APIENTRY is the
 * calling convention of the system's OpenGL library.
 */
#ifndef APIENTRY
#ifdef GL_APIENTRY
#define APIENTRY GL_APIENTRY
#else                                   /* GL_APIENTRY */
#define APIENTRY
#endif                                  /* GL_APIENTRY */
#endif                                  /* APIENTRY */
static void (APIENTRY *gl_GenFramebuffers)(GLsizei, GLuint *);
static void (APIENTRY *gl_DeleteFramebuffers)(GLsizei, const GLuint *);
static void (APIENTRY *gl_BindFramebuffer)(GLenum, GLuint);
static void (APIENTRY *gl_GenRenderbuffers)(GLsizei, GLuint *);
static void (APIENTRY *gl_DeleteRenderbuffers)(GLsizei, const GLuint *);
static void (APIENTRY *gl_BindRenderbuffer)(GLenum, GLuint);
static void (APIENTRY *gl_RenderbufferStorage)(GLenum, GLenum, GLsizei,
                                               GLsizei);
static void (APIENTRY *gl_FramebufferRenderbuffer)(GLenum, GLenum, GLenum,
                                                   GLuint);
static GLenum (APIENTRY *gl_CheckFramebufferStatus)(GLenum);
static void (APIENTRY *gl_BlitFramebuffer)(GLint, GLint, GLint, GLint, GLint,
                                           GLint, GLint, GLint, GLbitfield,
                                           GLenum);
static void (APIENTRY *gl_FramebufferTexture2D)(GLenum, GLenum, GLenum,
                                                GLuint, GLint);
static void (APIENTRY *gl_ActiveTexture)(GLenum);
static void gl_vsync(void);
static void app_black_l(void);

/*
 * A framebuffer object function: the OpenGL 3.0 name, else the EXT one.
 * OpenGL ES 3.0 has the first, and its libraries may answer for names
 * that it has not, so no other is asked for.
 */
static SDL_FunctionPointer glproc(const char *core)
{
   char ext[64];
   SDL_FunctionPointer f = SDL_GL_GetProcAddress(core);
   if (f == NULL && !usdl_gl_es()) {
      snprintf(ext, sizeof(ext), "%sEXT", core);
      f = SDL_GL_GetProcAddress(ext);
      }
   return f;
}

/*
 * The attributes of the contexts made from here on: a core profile
 * (macOS has it only as 4.1, forward compatible), or OpenGL ES 3.0.
 * They are set before every context is made, since SDL's own renderers
 * change them.
 */
static void glattributes(void)
{
   SDL_GL_ResetAttributes();
   /* SDL 3.4.2 asks for an sRGB framebuffer unless told not to, and
      finds no visual where the X server has none */
   SDL_GL_SetAttribute(SDL_GL_FRAMEBUFFER_SRGB_CAPABLE, 0);
   /* the one window gets finished frames: its own depth is never used */
   if (onewin())
      SDL_GL_SetAttribute(SDL_GL_DEPTH_SIZE, 0);
   if (usdl_gl_es()) {
      SDL_GL_SetAttribute(SDL_GL_CONTEXT_PROFILE_MASK,
                          SDL_GL_CONTEXT_PROFILE_ES);
      SDL_GL_SetAttribute(SDL_GL_CONTEXT_MAJOR_VERSION, 3);
      SDL_GL_SetAttribute(SDL_GL_CONTEXT_MINOR_VERSION, 0);
      return;
      }
   SDL_GL_SetAttribute(SDL_GL_CONTEXT_PROFILE_MASK,
                       SDL_GL_CONTEXT_PROFILE_CORE);
   SDL_GL_SetAttribute(SDL_GL_CONTEXT_MAJOR_VERSION,
                       glversions[glversion][0]);
   SDL_GL_SetAttribute(SDL_GL_CONTEXT_MINOR_VERSION,
                       glversions[glversion][1]);
#ifdef __APPLE__
   SDL_GL_SetAttribute(SDL_GL_CONTEXT_FLAGS,
                       SDL_GL_CONTEXT_FORWARD_COMPATIBLE_FLAG);
#endif                                  /* __APPLE__ */
}

/*
 * Choose those formats for the current context, when it is an OpenGL ES
 * one.  A canvas is shown by copying from a framebuffer that has its
 * texture, which a driver may not allow for a texture of the extension.
 */
static void glformats(void)
{
   unsigned int one = 1;
   GLuint tex = 0, fbo = 0;

   if (!usdl_gl_es())
      return;
   glupfmt = glreadfmt = GL_RGBA;
   gluptype = glreadtype = GL_UNSIGNED_BYTE;
   glupint = GL_RGBA8;
   if (*(unsigned char *)&one != 1)
      return;
   if (glextension("GL_EXT_read_format_bgra"))
      glreadfmt = GL_BGRA;
   if (glextension("GL_EXT_texture_format_BGRA8888"))
      glupfmt = glupint = GL_BGRA;
   else if (glextension("GL_APPLE_texture_format_BGRA8888")) {
      glupfmt = GL_BGRA;
      glupint = GL_RGBA;
      }
   else
      return;
   glGenTextures(1, &tex);
   glBindTexture(GL_TEXTURE_2D, tex);
   glTexImage2D(GL_TEXTURE_2D, 0, glupint, 1, 1, 0, glupfmt, gluptype, &one);
   gl_GenFramebuffers(1, &fbo);
   gl_BindFramebuffer(GL_FRAMEBUFFER, fbo);
   if (gl_FramebufferTexture2D)
      gl_FramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0,
                              GL_TEXTURE_2D, tex, 0);
   if (glGetError() != GL_NO_ERROR ||
       gl_CheckFramebufferStatus(GL_FRAMEBUFFER) != GL_FRAMEBUFFER_COMPLETE) {
      glupfmt = GL_RGBA;
      glupint = GL_RGBA8;
      }
   gl_BindFramebuffer(GL_FRAMEBUFFER, 0);
   gl_DeleteFramebuffers(1, &fbo);
   glBindTexture(GL_TEXTURE_2D, 0);
   glDeleteTextures(1, &tex);
   while (glGetError() != GL_NO_ERROR)
      ;
}

#define GLPROC(f, name) (*(SDL_FunctionPointer *)&(f) = glproc(name))

/*
 * In the phone window model (onewin()) there is one window, the one the
 * program opens, and one context, glroot, which is glshow and glread
 * too; glwin is that window, and the two framebuffers are one.  Every
 * 3D window draws into its framebuffer object with that context, and a
 * canvas is shown with it; 2D windows are OpenGL windows as well.  The
 * context is current in one thread at a time, glholder, or in none.
 * Every struct usdlgl is in glcanvases, and glgen counts the contexts
 * there have been: a phone's system can take the context away while
 * the program is in the background, and all its objects with it
 * (gl_reset_l()).
 */
#define GLNOTHREAD ((SDL_ThreadID)-1)   /* on its way to another thread */
static SDL_ThreadID glholder;
static struct usdlgl *glcanvases;
static int glgen;

/* make the one context current in this thread, if no other has it */
static int glone_take(void)
{
   SDL_ThreadID me = SDL_GetCurrentThreadID();

   if (glholder == me) return 1;
   if (glroot == NULL || glholder != 0) return 0;
   if (!SDL_GL_MakeCurrent(glwin, glroot)) return 0;
   glholder = me;
   return 1;
}

/* drop the root context, the direct-mode contexts and the hidden window */
static void glshutdown(void)
{
   if (onewin()) {
      if (glroot) {
         if (glshowfbo && SDL_GL_MakeCurrent(glwin, glroot))
            gl_DeleteFramebuffers(1, &glshowfbo);
         SDL_GL_MakeCurrent(glwin, NULL);
         SDL_GL_DestroyContext(glroot);
         }
      glroot = glshow = glread = NULL;
      glreadfbo = glshowfbo = 0;
      gldirect = 0;
      glholder = 0;
      if (glwin) SDL_DestroyWindow(glwin);
      glwin = NULL;
      free(appuw);
      appuw = NULL;
      return;
      }
   if (gl_DeleteFramebuffers && glwin) {
      if (glread && SDL_GL_MakeCurrent(glwin, glread)) {
         if (glreadfbo)
            gl_DeleteFramebuffers(1, &glreadfbo);
         }
      if (glshow && SDL_GL_MakeCurrent(glwin, glshow)) {
         if (glshowfbo)
            gl_DeleteFramebuffers(1, &glshowfbo);
         }
      SDL_GL_MakeCurrent(glwin, NULL);
      }
   if (glread) SDL_GL_DestroyContext(glread);
   if (glshow) SDL_GL_DestroyContext(glshow);
   glread = glshow = NULL;
   glreadfbo = glshowfbo = 0;
   gldirect = 0;
   if (glroot) SDL_GL_DestroyContext(glroot);
   glroot = NULL;
   if (glwin) SDL_DestroyWindow(glwin);
   glwin = NULL;
}

#ifdef __EMSCRIPTEN__
/*
 * What the C code asks OpenGL for at each frame, the clear color, the
 * color mask and the depth function, a browser gets from the process that
 * draws, and waits until that has done all it was given.  Answer from
 * what was set last.
 */
EM_JS(void, usdl_web_state, (void), {
   const gl = GLctx;
   if (Object.hasOwn(gl, "getParameter"))
      return;                           /* the canvas has one context */
   const get = gl.getParameter;
   const state = new Map();
   const keep = (what, name, value) => {
      const set = gl[name];
      state.set(what, value);
      gl[name] = (...v) => {
         state.set(what, v.length > 1 ? v : v[0]);
         set.apply(gl, v);
         };
      };

   keep(gl.COLOR_CLEAR_VALUE, "clearColor", [0, 0, 0, 0]);
   keep(gl.COLOR_WRITEMASK, "colorMask", [true, true, true, true]);
   keep(gl.DEPTH_FUNC, "depthFunc", gl.LESS);
   gl.getParameter = (what) => state.get(what) || get.call(gl, what);
   });
#endif                                  /* __EMSCRIPTEN__ */

/*
 * Make the root context on glwin, a core profile one of the newest
 * version there is, and look up the framebuffer functions.
 */
static int glcontext_l(void)
{
   glroot = SDL_GL_CreateContext(glwin);
   /* no such version: try the next older one */
   while (glroot == NULL && !usdl_gl_es() && glversion + 1 < NGLVERSIONS) {
      glversion++;
      glattributes();
      glroot = SDL_GL_CreateContext(glwin);
      }
   if (glroot == NULL) {
      snprintf(errbuf, sizeof(errbuf), "no OpenGL %s: %s",
               usdl_gl_es() ? "ES 3.0" : "3.3 core profile", SDL_GetError());
      glshutdown();
      return 0;
      }
   if (glGetString(GL_VERSION) == NULL) {
      /* Windows, where the driver makes OpenGL ES contexts with EGL alone */
      snprintf(errbuf, sizeof(errbuf),
               "no OpenGL %s that the OpenGL library reaches",
               usdl_gl_es() ? "ES 3.0" : "3.3 core profile");
      glshutdown();
      return 0;
      }
#ifdef __EMSCRIPTEN__
   usdl_web_state();
#endif                                  /* __EMSCRIPTEN__ */
   GLPROC(gl_GenFramebuffers, "glGenFramebuffers");
   GLPROC(gl_DeleteFramebuffers, "glDeleteFramebuffers");
   GLPROC(gl_BindFramebuffer, "glBindFramebuffer");
   GLPROC(gl_GenRenderbuffers, "glGenRenderbuffers");
   GLPROC(gl_DeleteRenderbuffers, "glDeleteRenderbuffers");
   GLPROC(gl_BindRenderbuffer, "glBindRenderbuffer");
   GLPROC(gl_RenderbufferStorage, "glRenderbufferStorage");
   GLPROC(gl_FramebufferRenderbuffer, "glFramebufferRenderbuffer");
   GLPROC(gl_CheckFramebufferStatus, "glCheckFramebufferStatus");
   if (!gl_GenFramebuffers || !gl_DeleteFramebuffers || !gl_BindFramebuffer ||
       !gl_GenRenderbuffers || !gl_DeleteRenderbuffers ||
       !gl_BindRenderbuffer || !gl_RenderbufferStorage ||
       !gl_FramebufferRenderbuffer || !gl_CheckFramebufferStatus) {
      snprintf(errbuf, sizeof(errbuf),
               "OpenGL has no framebuffer objects (version %s)",
               (char *)glGetString(GL_VERSION));
      glshutdown();
      return 0;
      }
   GLPROC(gl_BlitFramebuffer, "glBlitFramebuffer");
   GLPROC(gl_FramebufferTexture2D, "glFramebufferTexture2D");
   GLPROC(gl_ActiveTexture, "glActiveTexture");
   glformats();
   return 1;
}

#ifdef PhoneSystem
/*
 * app_orient_l() - the window opens with the size w x h: a window that
 * is not resizable keeps to the orientation of that size, upright or on
 * its side; a resizable one turns with the phone.  SDL is told with a
 * hint, since to it the window has the screen's size.  The orientations
 * that the app itself names, in SDL_ORIENTATIONS, go before this.  An
 * empty SDL_ORIENTATIONS names none, but only an override outranks it.
 */
static void app_orient_l(int w, int h, int flags)
{
   static int named = -1;
   const char *hint;

   if (named < 0) {
      hint = SDL_GetHint(SDL_HINT_ORIENTATIONS);
      named = (hint != NULL && *hint != '\0');
      }
   if (named)
      return;
   if (flags & USDL_RESIZABLE)
      SDL_ResetHint(SDL_HINT_ORIENTATIONS);
   else
      SDL_SetHintWithPriority(SDL_HINT_ORIENTATIONS,
                              (w > h) ? "LandscapeLeft LandscapeRight" :
                              "Portrait PortraitUpsideDown",
                              SDL_HINT_OVERRIDE);
}
#endif                                  /* PhoneSystem */

/*
 * Make the one window of the phone window model, w x h Unicon pixels
 * and hidden where a window can be, and the one context on it.
 */
static int app_make_l(char *title, int w, int h, int flags)
{
   SDL_WindowFlags wf = SDL_WINDOW_OPENGL;

   if ((appuw = calloc(1, sizeof(struct usdlwin))) == NULL) {
      snprintf(errbuf, sizeof(errbuf), "out of memory");
      return 0;
      }
   if (flags & USDL_RESIZABLE)  wf |= SDL_WINDOW_RESIZABLE;
   if (flags & USDL_BORDERLESS) wf |= SDL_WINDOW_BORDERLESS;
   if (uc_get_scale() > 1)      wf |= SDL_WINDOW_HIGH_PIXEL_DENSITY;
#ifdef PhoneSystem
   wf |= SDL_WINDOW_FULLSCREEN;         /* it fills the screen */
   app_orient_l(w, h, flags);
#else                                   /* PhoneSystem */
   wf |= SDL_WINDOW_HIDDEN;             /* shown once positioned */
#endif                                  /* PhoneSystem */
   glversion = 0;
   glattributes();
   glwin = appuw->win = SDL_CreateWindow(title ? title : "", w * winunit,
                                         h * winunit, wf);
   if (glwin == NULL) {
      snprintf(errbuf, sizeof(errbuf), "SDL_CreateWindow: %s",
               SDL_GetError());
      free(appuw);
      appuw = NULL;
      return 0;
      }
   if (!glcontext_l())
      return 0;
   glshow = glread = glroot;
   if (gl_BlitFramebuffer && gl_FramebufferTexture2D && gl_ActiveTexture)
      gl_GenFramebuffers(1, &glshowfbo);
   if (glshowfbo == 0) {
      snprintf(errbuf, sizeof(errbuf),
               "OpenGL cannot copy between framebuffers (version %s)",
               (char *)glGetString(GL_VERSION));
      glshutdown();
      return 0;
      }
   glreadfbo = glshowfbo;
   gldirect = 1;
   glholder = SDL_GetCurrentThreadID();
   appuw->direct = 1;
   appuw->glfull = 1;
   app_metrics_l();
   gl_vsync();
   return 1;
}

/*
 * Make the hidden window and the root context, a core profile one of the
 * newest version there is.
 */
static int glsetup(void)
{
   char *e;

   if (glwin) return 1;
   if (!usdl_init()) return 0;
   if (offmain()) {
      snprintf(errbuf, sizeof(errbuf),
               "3D windows can only be opened by the main thread");
      return 0;
      }
   /*
    * The phone window model has no hidden window.  A 3D window that is
    * opened hidden before any other needs the context all the same: the
    * one window is made for it, and open() takes it over later.
    */
   if (onewin())
      return app_make_l("", 16, 16, USDL_RESIZABLE);
   glversion = 0;
   glattributes();
   glwin = SDL_CreateWindow("Unicon 3D", 16, 16,
                            SDL_WINDOW_OPENGL | SDL_WINDOW_HIDDEN);
   if (glwin == NULL) {
      snprintf(errbuf, sizeof(errbuf), "OpenGL: %s", SDL_GetError());
      return 0;
      }
   if (!glcontext_l())
      return 0;
   /*
    * On-screen 3D windows are OpenGL windows unless UNICON_GLDIRECT=0
    * or OpenGL cannot copy between framebuffers.
    */
   e = getenv("UNICON_GLDIRECT");
   if (gl_BlitFramebuffer && gl_FramebufferTexture2D &&
       !(e && *e == '0')) {
      SDL_GL_MakeCurrent(glwin, glroot);
      glattributes();
      SDL_GL_SetAttribute(SDL_GL_SHARE_WITH_CURRENT_CONTEXT, 1);
      glshow = SDL_GL_CreateContext(glwin);
      SDL_GL_MakeCurrent(glwin, glroot);
      glattributes();
      SDL_GL_SetAttribute(SDL_GL_SHARE_WITH_CURRENT_CONTEXT, 1);
      glread = SDL_GL_CreateContext(glwin);
      SDL_GL_SetAttribute(SDL_GL_SHARE_WITH_CURRENT_CONTEXT, 0);
      if (glshow && glread && SDL_GL_MakeCurrent(glwin, glread)) {
         gl_GenFramebuffers(1, &glreadfbo);
         if (glreadfbo && SDL_GL_MakeCurrent(glwin, glshow)) {
            gl_GenFramebuffers(1, &glshowfbo);
            if (glshowfbo)
               gldirect = 1;
            }
         }
      /*
       * Both contexts and both framebuffers, or none.  A half-built
       * pair would leak for the life of the process, and frames would
       * fall back to being read into the canvas.
       */
      if (!gldirect) {
         if (glread && SDL_GL_MakeCurrent(glwin, glread)) {
            if (glreadfbo)
               gl_DeleteFramebuffers(1, &glreadfbo);
            }
         if (glshow && SDL_GL_MakeCurrent(glwin, glshow)) {
            if (glshowfbo)
               gl_DeleteFramebuffers(1, &glshowfbo);
            }
         SDL_GL_MakeCurrent(glwin, glroot);
         if (glread)
            SDL_GL_DestroyContext(glread);
         if (glshow)
            SDL_GL_DestroyContext(glshow);
         glread = glshow = NULL;
         glreadfbo = glshowfbo = 0;
         }
      SDL_GL_MakeCurrent(glwin, glroot);
      }
   return 1;
}

/*
 * Make the root context, if there is none yet, and a context current.
 * Returns 0 if there is no OpenGL core profile to be had.
 */
static int gl_setup_l(void)
{
   if (!glsetup()) return 0;
   if (SDL_GL_GetCurrentContext() == NULL)
      SDL_GL_MakeCurrent(glwin, glroot);
   return 1;
}

/*
 * UNICON_VSYNC=1 waits for the display's refresh at each frame, 0 does
 * not, -1 waits unless the frame is late; unset, the driver's setting
 * holds, as for an X11 build, and a phone and a web page wait, where
 * SDL would not.  SDL has no such setting on iOS, see ios_refresh_l().
 * Some drivers keep the setting per context, so it is set for each context
 * current on a window.  The one window follows a change of the variable.
 */
#define VSYNC_DRIVER (-9)

static int glvsync = VSYNC_DRIVER;      /* what was asked for last */

static int vsync_wanted(void)
{
   char *e = getenv("UNICON_VSYNC");

   if (e != NULL && *e)
      return atoi(e);
#if defined(PhoneSystem) || defined(__EMSCRIPTEN__)
   return 1;
#else                                   /* PhoneSystem || __EMSCRIPTEN__ */
   return VSYNC_DRIVER;
#endif                                  /* PhoneSystem || __EMSCRIPTEN__ */
}

#ifdef __EMSCRIPTEN__
/*
 * A page shows what was drawn once the program gives control back to
 * the browser, so each frame waits here: for the display's next refresh,
 * which is when the browser calls requestAnimationFrame() (not at all
 * while the page is hidden), or just until events were delivered.
 * SDL_GL_SwapWindow() would sleep instead, four milliseconds or more.
 */
EM_JS(void, __asyncjs__usdl_web_frame, (int refresh), {
   return new Promise((resolve) => {
      if (refresh)
         requestAnimationFrame(() => resolve());
      else {
         const c = new MessageChannel();
         c.port1.onmessage = () => { c.port1.close(); resolve(); };
         c.port2.postMessage(0);
         }
      });
   });
#endif                                  /* __EMSCRIPTEN__ */

#if defined(PhoneSystem) && defined(__APPLE__)
/*
 * iOS takes frames faster than its display shows them.  A thread has a
 * CADisplayLink, which calls link_refresh() at each refresh; it is paused
 * while no frames come.
 */
#define LINK_REST 0.25                  /* seconds without a frame to pause */
#define LINK_LATE 50                    /* milliseconds to wait at most */

static SDL_Mutex *linkmtx;              /* guards what follows */
static SDL_Condition *linkcond;
static Uint64 linkcount;                /* refreshes so far, */
static Uint64 linkshown;                /* and at the last frame */
static int linkruns;                    /* not paused */
static int linkframe;                   /* a frame came since it was asked */

/* of the Objective-C runtime, whose headers leave them out */
extern void *objc_autoreleasePoolPush(void);
extern void objc_autoreleasePoolPop(void *pool);

static void link_refresh(id self, SEL name, id link)
{
   (void)self; (void)name; (void)link;
   SDL_LockMutex(linkmtx);
   linkcount++;
   SDL_BroadcastCondition(linkcond);
   SDL_UnlockMutex(linkmtx);
}

/*
 * The thread, where UniconRefresh is a class with the method refresh::
 *
 *    link = [CADisplayLink displayLinkWithTarget: [[UniconRefresh alloc] init]
 *                                       selector: @selector(refresh:)];
 *    [link addToRunLoop: [NSRunLoop currentRunLoop]
 *               forMode: NSDefaultRunLoopMode];
 */
static int SDLCALL link_thread(void *arg)
{
   id (*get)(id, SEL) = (id (*)(id, SEL))objc_msgSend;
   void (*rest)(id, SEL, BOOL) = (void (*)(id, SEL, BOOL))objc_msgSend;
   SEL refresh = sel_registerName("refresh:");
   SEL paused = sel_registerName("setPaused:");
   Class c;
   id link;
   void *pool;

   (void)arg;
   pool = objc_autoreleasePoolPush();   /* for the thread's own life */
   c = objc_allocateClassPair(objc_getClass("NSObject"), "UniconRefresh", 0);
   class_addMethod(c, refresh, (IMP)link_refresh, "v@:@");
   objc_registerClassPair(c);
   link = ((id (*)(id, SEL, id, SEL))objc_msgSend)(
      (id)objc_getClass("CADisplayLink"),
      sel_registerName("displayLinkWithTarget:selector:"),
      get(get((id)c, sel_registerName("alloc")), sel_registerName("init")),
      refresh);
   rest(link, paused, YES);
   ((void (*)(id, SEL, id, id))objc_msgSend)(
      link, sel_registerName("addToRunLoop:forMode:"),
      get((id)objc_getClass("NSRunLoop"), sel_registerName("currentRunLoop")),
      (id)kCFRunLoopDefaultMode);

   SDL_LockMutex(linkmtx);
   for (;;) {
      while (!linkframe)
         SDL_WaitCondition(linkcond, linkmtx);
      linkruns = 1;
      rest(link, paused, NO);
      while (linkframe) {
         linkframe = 0;
         SDL_UnlockMutex(linkmtx);
         pool = objc_autoreleasePoolPush();
         CFRunLoopRunInMode(kCFRunLoopDefaultMode, LINK_REST, false);
         objc_autoreleasePoolPop(pool);
         SDL_LockMutex(linkmtx);
         }
      rest(link, paused, YES);
      linkruns = 0;
      }
   return 0;
}

/*
 * Wait until the display was refreshed since the last frame.  The first
 * frame after a rest is shown at once.
 */
static void ios_refresh_l(void)
{
   if (linkmtx == NULL) {
      SDL_Thread *t;
      if (linkcond == NULL && (linkcond = SDL_CreateCondition()) == NULL)
         return;
      if ((linkmtx = SDL_CreateMutex()) == NULL)
         return;
      if ((t = SDL_CreateThread(link_thread, "refresh", NULL)) != NULL)
         SDL_DetachThread(t);
      }
   SDL_LockMutex(linkmtx);
   while (linkruns && linkcount == linkshown)
      if (!SDL_WaitConditionTimeout(linkcond, linkmtx, LINK_LATE)) break;
   linkshown = linkcount;
   linkframe = 1;
   SDL_BroadcastCondition(linkcond);
   SDL_UnlockMutex(linkmtx);
}
#endif                                  /* PhoneSystem && __APPLE__ */

/*
 * Show the frame that was copied to uw's window.
 */
static void gl_frame_l(struct usdlwin *uw)
{
#ifdef __EMSCRIPTEN__
   (void)uw;
   __asyncjs__usdl_web_frame(glvsync != 0);
#else                                   /* __EMSCRIPTEN__ */
#if defined(__APPLE__) && TARGET_OS_IPHONE
   if (glvsync != 0) ios_refresh_l();
   /* what iOS shows is the renderbuffer that is bound: SDL's, not ours */
   gl_BindRenderbuffer(GL_RENDERBUFFER, (GLuint)SDL_GetNumberProperty(
      SDL_GetWindowProperties(uw->win),
      SDL_PROP_WINDOW_UIKIT_OPENGL_RENDERBUFFER_NUMBER, 0));
#endif                                  /* iOS */
   SDL_GL_SwapWindow(uw->win);
#endif                                  /* __EMSCRIPTEN__ */
}

static void gl_vsync(void)
{
   int n = vsync_wanted();

   glvsync = n;
   if (n != VSYNC_DRIVER && !SDL_GL_SetSwapInterval(n) && n < 0)
      SDL_GL_SetSwapInterval(1);
}

/*
 * Can uw, a new OpenGL window, show frames?  The contexts were made for
 * glwin; glshow stands for them all.
 */
static int gl_window_l(struct usdlwin *uw)
{
   int ok;
   GLSAVE;
   ok = SDL_GL_MakeCurrent(uw->win, glshow);
   if (ok) gl_vsync();
   GLRESTORE;
   if (!ok) return 0;
   uw->direct = 1;
   uw->glfull = 1;
   return 1;
}

/*
 * Make uw, a window with a renderer, an OpenGL window; 0 if it cannot be.
 * It is tried once, when a 3D subwindow has something to show.  Only
 * SDL's OpenGL renderer has a way to do that to a window there is, which
 * may be to replace the system's window by another like it.
 */
static int gl_convert_l(struct usdlwin *uw)
{
   SDL_Renderer *ren;

   if (uw->direct) return 1;
   if (uw->gltried || !gldirect || offmain()) return 0;
   uw->gltried = 1;
   {
   GLSAVE;
   if (uw->tex) SDL_DestroyTexture(uw->tex);
   if (uw->ren) SDL_DestroyRenderer(uw->ren);
   uw->tex = NULL;
   uw->ren = NULL;
   if (!(SDL_GetWindowFlags(uw->win) & SDL_WINDOW_OPENGL)) {
      SDL_StopTextInput(uw->win);
      glattributes();
      ren = SDL_CreateRenderer(uw->win, "opengl");
      if (ren) SDL_DestroyRenderer(ren);
      SDL_StartTextInput(uw->win);
      }
   GLRESTORE;
   }
   uw->redraw = 1;
   if ((SDL_GetWindowFlags(uw->win) & SDL_WINDOW_OPENGL) && gl_window_l(uw))
      return 1;
   renderer_l(uw);
   return 0;
}

/*
 * Let g draw for uw, an OpenGL window: its context is current on uw.
 */
static int gl_attach_l(struct usdlgl *g, struct usdlwin *uw)
{
   if (g == NULL || uw == NULL || !uw->direct || offmain()) return 0;
   if (onewin() && !glone_take()) return 0;
   if (!SDL_GL_MakeCurrent(uw->win, g->ctx)) {
      SDL_GL_MakeCurrent(glwin, g->ctx);
      return 0;
      }
   if (g->uw) g->uw->gl = NULL;
   if (uw->gl) uw->gl->uw = NULL;
   g->uw = uw;
   uw->gl = g;
   uw->glfull = 1;
   gl_BindFramebuffer(GL_FRAMEBUFFER, g->fbo);
   gl_vsync();
   return 1;
}

/*
 * uw is closing: its context goes back to glwin.  A context current
 * on it in this thread moves to glwin too.
 */
static void gl_unlink_l(struct usdlwin *uw)
{
   SDL_GLContext cur;
   if (uw->gl) {
      uw->gl->uw = NULL;
      uw->gl = NULL;
      }
   if (uw->direct && SDL_GL_GetCurrentWindow() == uw->win &&
       (cur = SDL_GL_GetCurrentContext()) != NULL)
      SDL_GL_MakeCurrent(glwin, cur);
}

/* drop what showing uw needed; the main thread, before uw is destroyed */
static void gl_forget_l(struct usdlwin *uw)
{
   if (!uw->direct || uw->gltex == 0) return;
   {
   GLSAVE;
   if (SDL_GL_MakeCurrent(glwin, glread)) {
      gl_BindFramebuffer(GL_FRAMEBUFFER, glreadfbo);
      glDeleteTextures(1, &uw->gltex);
      }
   GLRESTORE;
   }
   uw->gltex = 0;
}

/*
 * Copy the top left of the read framebuffer, fw x fh device pixels at s
 * per Unicon pixel, to the top left of uw's window, the frames of the panes
 * over it, and show it.  With flip, the framebuffer's rows go top down (a
 * canvas).  With panes, it is glshow's.
 */
static void gl_blit_l(struct usdlwin *uw, int fw, int fh, int s, int flip,
                      struct usdlpane *pane, int npanes)
{
   int ww, wh, ow, oh, vw, vh, sw, sh, dw, dh;
   int left = 0, top = 0, aw, ah;       /* Unicon's part, in device pixels */
   GLuint fb = 0;                       /* the window's own framebuffer */
   GLfloat cc[4];
   GLboolean cm[4];

   uw->paned = (npanes > 0);
   SDL_GetWindowSize(uw->win, &ww, &wh);
   if (!SDL_GetWindowSizeInPixels(uw->win, &ow, &oh)) {
      ow = ww; oh = wh;
      }
   if (ww < 1) ww = 1;
   if (wh < 1) wh = 1;
   aw = ow;
   ah = oh;
   if (uw == appuw) {
      if (vsync_wanted() != glvsync)
         gl_vsync();
      /*
       * The safe area, and in it the whole Unicon pixels; the size from
       * here on is in Unicon pixels.  On iOS a window's framebuffer is
       * an object that SDL makes, not 0.
       */
      SDL_Rect r;
      app_area_l(&r);
      left = r.x * ow / ww;
      top = r.y * oh / wh;
      aw = (r.w / winunit) * winunit * ow / ww;
      ah = (r.h / winunit) * winunit * oh / wh;
      ww = r.w / winunit;
      wh = r.h / winunit;
      fb = (GLuint)SDL_GetNumberProperty(SDL_GetWindowProperties(uw->win),
              SDL_PROP_WINDOW_UIKIT_OPENGL_FRAMEBUFFER_NUMBER, 0);
      }
   vw = ww < fw / s ? ww : fw / s;
   vh = wh < fh / s ? wh : fh / s;
   sw = vw * s;
   sh = vh * s;
   dw = vw * aw / ww;
   dh = vh * ah / wh;
   top = oh - top;                      /* OpenGL counts rows upwards */
   gl_BindFramebuffer(GL_DRAW_FRAMEBUFFER, fb);
   glGetFloatv(GL_COLOR_CLEAR_VALUE, cc);
   glGetBooleanv(GL_COLOR_WRITEMASK, cm);
   glClearColor(0, 0, 0, 1);
   /*
    * Black where nothing is shown.  A browser clears the canvas itself at
    * the first drawing of a frame, for which it does not take a blit, so
    * there the clear comes first always.
    */
#ifndef __EMSCRIPTEN__
   if (dw < ow || dh < oh)
#endif                                  /* __EMSCRIPTEN__ */
      {
      glColorMask(GL_TRUE, GL_TRUE, GL_TRUE, GL_TRUE);
      glClear(GL_COLOR_BUFFER_BIT);
      }
   if (flip)
      gl_BlitFramebuffer(0, sh, sw, 0, left, top - dh, left + dw, top,
                         GL_COLOR_BUFFER_BIT,
                         (sw == dw && sh == dh) ? GL_NEAREST : GL_LINEAR);
   else
      gl_BlitFramebuffer(0, fh - sh, sw, fh, left, top - dh, left + dw, top,
                         GL_COLOR_BUFFER_BIT,
                         (sw == dw && sh == dh) ? GL_NEAREST : GL_LINEAR);
   for (; npanes > 0; pane++, npanes--) {
      struct usdlgl *g = pane->gl;
      int x0 = pane->cx, y0 = pane->cy;
      int x1 = x0 + pane->cw, y1 = y0 + pane->ch;
      if (x0 < 0) x0 = 0;
      if (y0 < 0) y0 = 0;
      if (x1 > vw) x1 = vw;
      if (y1 > vh) y1 = vh;
      if (x1 > pane->x + g->w / s) x1 = pane->x + g->w / s;
      if (y1 > pane->y + g->h / s) y1 = pane->y + g->h / s;
      if (x0 >= x1 || y0 >= y1) continue;
      gl_FramebufferRenderbuffer(GL_READ_FRAMEBUFFER, GL_COLOR_ATTACHMENT0,
                                 GL_RENDERBUFFER, g->color);
      gl_BlitFramebuffer((x0 - pane->x) * s, g->h - (y1 - pane->y) * s,
                         (x1 - pane->x) * s, g->h - (y0 - pane->y) * s,
                         left + x0 * aw / ww, top - y1 * ah / wh,
                         left + x1 * aw / ww, top - y0 * ah / wh,
                         GL_COLOR_BUFFER_BIT,
                         (sw == dw && sh == dh) ? GL_NEAREST : GL_LINEAR);
      /* let go of g's storage, which g may delete in its own context */
      gl_FramebufferRenderbuffer(GL_READ_FRAMEBUFFER, GL_COLOR_ATTACHMENT0,
                                 GL_RENDERBUFFER, 0);
      }
   /* opaque, should the window have alpha a compositor would use */
   glColorMask(GL_FALSE, GL_FALSE, GL_FALSE, GL_TRUE);
   glClear(GL_COLOR_BUFFER_BIT);
   glColorMask(cm[0], cm[1], cm[2], cm[3]);
   glClearColor(cc[0], cc[1], cc[2], cc[3]);
   gl_frame_l(uw);
}

/*
 * Give the texture that is bound the w x h device pixels of canvas c at
 * (x,y), as its whole image if whole is set.  Returns 0 if there is no
 * memory for it.
 */
static int gl_upload_l(struct ucanvas *c, int x, int y, int w, int h,
                       int whole)
{
   unsigned int *px = c->px + (long)y * c->pw + x, *tmp = NULL;
   int j;

   glPixelStorei(GL_UNPACK_ALIGNMENT, 4);
   if (glupfmt == GL_RGBA) {
      if ((tmp = malloc((size_t)w * h * sizeof(unsigned int))) == NULL)
         return 0;
      for (j = 0; j < h; j++)
         glrgba(tmp + (size_t)j * w, px + (size_t)j * c->pw, w, 0);
      px = tmp;
      glPixelStorei(GL_UNPACK_ROW_LENGTH, 0);
      }
   else
      glPixelStorei(GL_UNPACK_ROW_LENGTH, c->pw);
   if (whole)
      glTexImage2D(GL_TEXTURE_2D, 0, glupint, w, h, 0, glupfmt, gluptype, px);
   else
      glTexSubImage2D(GL_TEXTURE_2D, 0, x, y, w, h, glupfmt, gluptype, px);
   free(tmp);
   return 1;
}

/*
 * What showing or reading a canvas changes in the one context of the
 * phone window model, which is the renderer's context too: glkeep_l()
 * notes it, and glback_l() puts it back.
 */
struct glkeep {
   GLint draw, read;                    /* framebuffers */
   GLint unit, tex;                     /* texture unit, and unit 0's */
   GLint rowlen, align;                 /* of pixels given to OpenGL */
   GLboolean scissor;
   };

static void glkeep_l(struct glkeep *k)
{
   glGetIntegerv(GL_DRAW_FRAMEBUFFER_BINDING, &k->draw);
   glGetIntegerv(GL_READ_FRAMEBUFFER_BINDING, &k->read);
   glGetIntegerv(GL_ACTIVE_TEXTURE, &k->unit);
   gl_ActiveTexture(GL_TEXTURE0);
   glGetIntegerv(GL_TEXTURE_BINDING_2D, &k->tex);
   glGetIntegerv(GL_UNPACK_ROW_LENGTH, &k->rowlen);
   glGetIntegerv(GL_UNPACK_ALIGNMENT, &k->align);
   k->scissor = glIsEnabled(GL_SCISSOR_TEST);
   if (k->scissor) glDisable(GL_SCISSOR_TEST);
}

static void glback_l(struct glkeep *k)
{
   if (k->scissor) glEnable(GL_SCISSOR_TEST);
   glPixelStorei(GL_UNPACK_ALIGNMENT, k->align);
   glPixelStorei(GL_UNPACK_ROW_LENGTH, k->rowlen);
   glBindTexture(GL_TEXTURE_2D, (GLuint)k->tex);
   gl_ActiveTexture((GLenum)k->unit);
   gl_BindFramebuffer(GL_DRAW_FRAMEBUFFER, (GLuint)k->draw);
   gl_BindFramebuffer(GL_READ_FRAMEBUFFER, (GLuint)k->read);
}

/*
 * Show canvas c in OpenGL window uw: upload what changed, then copy it,
 * and the frames of the panes over it.
 */
static void gl_present_l(struct usdlwin *uw, struct ucanvas *c,
                         struct usdlpane *pane, int npanes)
{
   int s = c->scale;
   struct glkeep keep;
   GLSAVE;

   if (!SDL_GL_MakeCurrent(uw->win, glshow)) {
      GLRESTORE;
      return;
      }
   if (onewin())
      glkeep_l(&keep);
   gl_BindFramebuffer(GL_FRAMEBUFFER, glshowfbo);
   if (uw->gl && uw->gl->stale) {
      /* the window shows the frame, not the canvas: show it again */
      struct usdlgl *g = uw->gl;
      if (inners != NULL) {
         c->dirty = 0;
         glback_l(&keep);
         GLRESTORE;
         if (app_soon_l())
            appdirty = 1;
         else
            app_compose_l();
         return;
         }
      gl_FramebufferRenderbuffer(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0,
                                 GL_RENDERBUFFER, g->color);
      gl_blit_l(uw, g->w, g->h, uc_get_scale(), 0, NULL, 0);
      /* blit left the window bound; detach from glshow's framebuffer */
      gl_BindFramebuffer(GL_FRAMEBUFFER, glshowfbo);
      gl_FramebufferRenderbuffer(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0,
                                 GL_RENDERBUFFER, 0);
      c->dirty = 0;
      if (onewin())
         glback_l(&keep);
      GLRESTORE;
      return;
      }
   if (uw->gltex == 0)
      glGenTextures(1, &uw->gltex);
   glBindTexture(GL_TEXTURE_2D, uw->gltex);
   if (uw->gltw != c->pw || uw->glth != c->ph) {
      glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
      glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_NEAREST);
      if (gl_upload_l(c, 0, 0, c->pw, c->ph, 1)) {
         uw->gltw = c->pw;
         uw->glth = c->ph;
         }
      }
   else if (uw->glfull)
      gl_upload_l(c, 0, 0, c->pw, c->ph, 0);
   else if (c->dirty) {
      int x0 = c->dx0 < 0 ? 0 : c->dx0, y0 = c->dy0 < 0 ? 0 : c->dy0;
      int x1 = c->dx1 >= c->width ? c->width - 1 : c->dx1;
      int y1 = c->dy1 >= c->height ? c->height - 1 : c->dy1;
      if (x0 <= x1 && y0 <= y1)
         gl_upload_l(c, x0 * s, y0 * s, (x1 - x0 + 1) * s,
                     (y1 - y0 + 1) * s, 0);
      }
   c->dirty = 0;
   uw->glfull = 0;
   glBindTexture(GL_TEXTURE_2D, 0);
   if (inners != NULL) {
      glback_l(&keep);
      GLRESTORE;
      if (app_soon_l())
         appdirty = 1;
      else
         app_compose_l();
      return;
      }
   gl_FramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0,
                           GL_TEXTURE_2D, uw->gltex, 0);
   gl_blit_l(uw, c->pw, c->ph, s, 1, pane, npanes);
   if (onewin())
      glback_l(&keep);
   GLRESTORE;
}

/*
 * inner_open_l() - open a window in the one window, in front of the rest.
 */
static struct usdlwin *inner_open_l(char *title, int x, int y, int w, int h,
                                    int flags, void *owner)
{
   struct usdlwin *uw, *other;
   int fw, fh, aw, ah;

   if ((uw = calloc(1, sizeof(struct usdlwin))) == NULL) {
      snprintf(errbuf, sizeof(errbuf), "out of memory");
      return NULL;
      }
   uw->win = appuw->win;
   uw->owner = owner;
   uw->direct = 1;
   uw->glfull = 1;
   uw->barold = 1;
   uw->inner = 1;
   uw->w = w;
   uw->h = h;
   uw->fit = 1;
   uw->plain = (flags & USDL_BORDERLESS) != 0;
   uw->resizable = (flags & USDL_RESIZABLE) != 0;
   uw->title = strdup(title ? title : "");
   uw->next = windows;
   windows = uw;
   if (inners == NULL && appuw->owner != NULL) {
      /* the first window's panes go into its canvas: see gl_panes_l() */
      struct usdl_event ev;
      base_event(&ev, USDL_EV_EXPOSE, appuw, SDL_GetTicksNS());
      push_event(&ev);
      appuw->redraw = 1;
      }
   uw->over = inners;
   inners = uw;

   /* in the middle of the first window, or a little further on */
   app_size_l(&aw, &ah);
   inner_frame(uw, &fw, &fh);
   uw->x = (aw - fw) / 2;
   uw->y = (ah - fh) / 2;
   if (uw->x < 0) uw->x = 0;
   if (uw->y < 0) uw->y = 0;
   for (other = uw->over; other != NULL; other = other->over)
      if (inner_visible(other)) {
         uw->x += bar_height();
         uw->y += bar_height();
         }
   if (x != USDL_POS_UNDEFINED && y != USDL_POS_UNDEFINED)
      inner_place_l(uw, x, y);
   app_state_l(uw, (flags & USDL_HIDDEN) ? USDL_STATE_HIDDEN :
               (flags & USDL_MINIMIZED) ? USDL_STATE_ICONIC :
               USDL_STATE_NORMAL);
   return uw;
}

/*
 * close_l() of a window in the one window, which is off the list of windows.
 */
static void inner_close_l(struct usdlwin *uw)
{
   uw->owner = NULL;
   inner_leave(uw);
   inner_unlink(uw);
   if (glone_take()) {
      if (uw->gltex) glDeleteTextures(1, &uw->gltex);
      if (uw->bartex) glDeleteTextures(1, &uw->bartex);
      }
   free(uw->title);
   free(uw);
   app_fit_l();
   if (inners == NULL && appuw->owner == NULL) {
      appdirty = 0;
      app_black_l();
      return;
      }
   if (inners == NULL)
      install_cursor(appuw->cursor);
   app_shown_l();
}

/*
 * Draw the title bar of uw, and give it to OpenGL as a texture.
 */
static void inner_bar_l(struct usdlwin *uw)
{
   static struct ucfont *font;
   struct ucanvas *c;
   struct ucgc gc;
   struct ucpoint p[4];
   int high = bar_height(), w = uw->w + 2 * EDGE, m = high * 3 / 8, n, room;

   if (font == NULL &&
       (font = uc_font_open("sans", UC_FONT_SANS, high * 5 / 8, NULL)) == NULL)
      return;
   uc_gc_init(&gc);
   gc.bg = (uw == keywin) ? 0x35506B : 0x7A828A;
   gc.fg = 0xFFFFFF;
   if ((c = uc_canvas_new(w, high, gc.bg)) == NULL)
      return;
   room = w - high - 3 * EDGE;
   for (n = (int)strlen(uw->title); n > 0; n--)
      if (uc_text_width(font, uw->title, n) <= room)
         break;
   uc_draw_text(c, &gc, font, 3 * EDGE, (high + uc_font_ascent(font) -
                uc_font_descent(font)) / 2, uw->title, n, 0);
   /* the box that closes it */
   p[0].x = p[3].x = w - high + m;
   p[1].x = p[2].x = w - m;
   p[0].y = p[2].y = m;
   p[1].y = p[3].y = high - m;
   gc.linewidth = 2;
   uc_draw_segments(c, &gc, p, 2);

   if (uw->bartex == 0)
      glGenTextures(1, &uw->bartex);
   glBindTexture(GL_TEXTURE_2D, uw->bartex);
   glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
   glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_NEAREST);
   gl_upload_l(c, 0, 0, c->pw, c->ph, 1);
   uc_canvas_free(c);
   uw->barold = 0;
}

/*
 * Where Unicon pixels of the one window are in its framebuffer: a pixel is
 * size device pixels, the first one at left and, from below, at top.
 */
struct glplace {
   float left, top, size;
   };

/*
 * The device pixels of w x h Unicon pixels at (x,y): d has the left, the
 * lower, the right and the upper side.
 */
static void gl_rect(struct glplace *at, float x, float y, float w, float h,
                    int *d)
{
   d[0] = (int)(at->left + x * at->size + 0.5f);
   d[1] = (int)(at->top - (y + h) * at->size + 0.5f);
   d[2] = (int)(at->left + (x + w) * at->size + 0.5f);
   d[3] = (int)(at->top - y * at->size + 0.5f);
}

static void gl_fill(int *d, unsigned int rgb)
{
   glEnable(GL_SCISSOR_TEST);
   glScissor(d[0], d[1], d[2] - d[0], d[3] - d[1]);
   glClearColor((rgb >> 16) / 255.0f, ((rgb >> 8) & 255) / 255.0f,
                (rgb & 255) / 255.0f, 1);
   glClear(GL_COLOR_BUFFER_BIT);
   glDisable(GL_SCISSOR_TEST);
}

/*
 * Copy the w x h Unicon pixels of texture tex, whose rows go top down, or
 * of the frame of g, to (x,y), drawn fit times as large.
 */
static void gl_put(struct glplace *at, unsigned int tex, struct usdlgl *g,
                   float x, float y, int w, int h, float fit)
{
   int d[4], s = uc_get_scale(), low = 0, up = h * s;

   if (w <= 0 || h <= 0) return;
   gl_rect(at, x, y, w * fit, h * fit, d);
   if (g != NULL) {
      gl_FramebufferRenderbuffer(GL_READ_FRAMEBUFFER, GL_COLOR_ATTACHMENT0,
                                 GL_RENDERBUFFER, g->color);
      low = g->h - h * s;
      up = g->h;
      }
   else {
      gl_FramebufferTexture2D(GL_READ_FRAMEBUFFER, GL_COLOR_ATTACHMENT0,
                              GL_TEXTURE_2D, tex, 0);
      low = h * s;
      up = 0;
      }
   gl_BlitFramebuffer(0, low, w * s, up, d[0], d[1], d[2], d[3],
                      GL_COLOR_BUFFER_BIT,
                      (d[2] - d[0] == w * s && d[3] - d[1] == h * s) ?
                      GL_NEAREST : GL_LINEAR);
}

/* copy what uw, w x h, shows to (x,y): its last frame, or its canvas */
static void gl_put_window(struct glplace *at, struct usdlwin *uw, float x,
                          float y, int w, int h)
{
   /* a canvas read back from the frame is not in the texture yet */
   struct usdlgl *g = (uw->gl && (uw->gl->stale || uw->glfull)) ?
                      uw->gl : NULL;
   int s = uc_get_scale(), d[4];
   int cw = (g ? g->w : uw->gltw) / s, ch = (g ? g->h : uw->glth) / s;
   float fit = uw->inner ? uw->fit : 1;

   if (cw < w || ch < h) {
      gl_rect(at, x, y, w * fit, h * fit, d);
      gl_fill(d, 0);
      }
   if (g != NULL || uw->gltex != 0)
      gl_put(at, uw->gltex, g, x, y, cw < w ? cw : w, ch < h ? ch : h, fit);
}

/*
 * app_round_l() - whether every window that had a new 3D frame when the
 * windows were shown last has one again.  A program that draws several of
 * them by turns then waits once for the display in each round, not once for
 * each window.  The frames of a round that is not complete are shown when
 * the program looks for events (app_flush_l()).
 */
static int app_round_l(void)
{
   struct usdlwin *uw;

   for (uw = windows; uw != NULL; uw = uw->next)
      if (uw->wasframed && !uw->framed && uw->owner != NULL &&
          (uw->inner ? inner_visible(uw) : uw->state == USDL_STATE_NORMAL))
         return 0;
   return 1;
}

/*
 * app_compose_l() - show the first window and all those in it, each as it
 * was last given to OpenGL.  What the first window shows with panes, alone,
 * is whole already, and its canvas is not.
 */
static void app_compose_l(void)
{
   struct usdlwin *uw;
   struct glplace at;
   struct glkeep keep;
   SDL_Rect r;
   GLint box[4];
   GLfloat cc[4];
   GLboolean cm[4];
   int d[4], ww, wh, ow, oh, w, h;
   float x, y;
   GLSAVE;

   appdirty = 1;                        /* until it is done */
   if (offmain() || glbackground || !glone_take() ||
       !SDL_GL_MakeCurrent(glwin, glroot))
      return;
   appdirty = 0;
   if (appuw->paned && inners == NULL && appuw->owner != NULL)
      return;
   appuw->paned = 0;
   if (vsync_wanted() != glvsync)
      gl_vsync();
   glkeep_l(&keep);
   glGetIntegerv(GL_SCISSOR_BOX, box);
   glGetFloatv(GL_COLOR_CLEAR_VALUE, cc);
   glGetBooleanv(GL_COLOR_WRITEMASK, cm);
   for (uw = inners; uw != NULL; uw = uw->over)
      if (uw->barold && !uw->plain && inner_visible(uw))
         inner_bar_l(uw);
   glBindTexture(GL_TEXTURE_2D, 0);

   SDL_GetWindowSize(glwin, &ww, &wh);
   if (!SDL_GetWindowSizeInPixels(glwin, &ow, &oh)) {
      ow = ww; oh = wh;
      }
   if (ww < 1) ww = 1;
   app_area_l(&r);
   at.size = (float)winunit * ow / ww;
   at.left = (float)r.x * ow / ww;
   at.top = oh - (float)r.y * ow / ww;
   gl_BindFramebuffer(GL_DRAW_FRAMEBUFFER, (GLuint)SDL_GetNumberProperty(
      SDL_GetWindowProperties(glwin),
      SDL_PROP_WINDOW_UIKIT_OPENGL_FRAMEBUFFER_NUMBER, 0));
   gl_BindFramebuffer(GL_READ_FRAMEBUFFER, glshowfbo);
   glColorMask(GL_TRUE, GL_TRUE, GL_TRUE, GL_TRUE);
   d[0] = d[1] = 0;
   d[2] = ow;
   d[3] = oh;
   gl_fill(d, appgrown ? 0x565B61 : 0);

   if (appuw->owner != NULL && appuw->state != USDL_STATE_HIDDEN) {
      app_size_l(&w, &h);
      gl_put_window(&at, appuw, 0, 0, w, h);
      }
   for (uw = inners; uw != NULL; uw = uw->over) {
      if (!inner_visible(uw)) continue;
      if (!uw->plain) {
         inner_frame(uw, &w, &h);
         gl_rect(&at, (float)uw->x, (float)uw->y, w * uw->fit, h * uw->fit,
                 d);
         gl_fill(d, (uw == keywin) ? 0x35506B : 0x7A828A);
         if (uw->bartex)
            gl_put(&at, uw->bartex, NULL, (float)uw->x, (float)uw->y, w,
                   bar_height(), uw->fit);
         }
      inner_corner(uw, &x, &y);
      gl_put_window(&at, uw, x, y, uw->w, uw->h);
      }

   gl_FramebufferRenderbuffer(GL_READ_FRAMEBUFFER, GL_COLOR_ATTACHMENT0,
                              GL_RENDERBUFFER, 0);
   /* opaque, should the window have alpha a compositor would use */
   glClearColor(0, 0, 0, 1);
   glColorMask(GL_FALSE, GL_FALSE, GL_FALSE, GL_TRUE);
   glClear(GL_COLOR_BUFFER_BIT);
   glColorMask(cm[0], cm[1], cm[2], cm[3]);
   glClearColor(cc[0], cc[1], cc[2], cc[3]);
   glScissor(box[0], box[1], box[2], box[3]);
   gl_frame_l(appuw);
   appshown = SDL_GetTicks();
   for (uw = windows; uw != NULL; uw = uw->next) {
      uw->wasframed = uw->framed;
      uw->framed = 0;
      }
   glback_l(&keep);
   GLRESTORE;
}

static struct usdlgl *gl_open_l(void)
{
   struct usdlgl *g;

   if (!glsetup()) return NULL;
   if (offmain()) {                     /* glsetup() refuses only once */
      snprintf(errbuf, sizeof(errbuf),
               "3D windows can only be opened by the main thread");
      return NULL;
      }
   if ((g = calloc(1, sizeof(struct usdlgl))) == NULL) {
      snprintf(errbuf, sizeof(errbuf), "out of memory");
      return NULL;
      }
   if (onewin()) {
      /* the one context draws for it */
      if (!glone_take()) {
         snprintf(errbuf, sizeof(errbuf),
                  "another thread is drawing with OpenGL");
         free(g);
         return NULL;
         }
      g->ctx = glroot;
      gl_GenFramebuffers(1, &g->fbo);
      gl_GenRenderbuffers(1, &g->color);
      gl_GenRenderbuffers(1, &g->depth);
      gl_BindFramebuffer(GL_FRAMEBUFFER, g->fbo);
#ifndef GraphicsGLES
      if (!usdl_gl_es())
         glPointSize((GLfloat)uc_get_scale());
#endif                                  /* GraphicsGLES */
      g->next = glcanvases;
      glcanvases = g;
      return g;
      }
   SDL_GL_MakeCurrent(glwin, glroot);
   glattributes();
   SDL_GL_SetAttribute(SDL_GL_SHARE_WITH_CURRENT_CONTEXT, 1);
   g->ctx = SDL_GL_CreateContext(glwin);
   SDL_GL_SetAttribute(SDL_GL_SHARE_WITH_CURRENT_CONTEXT, 0);
   if (g->ctx == NULL || !SDL_GL_MakeCurrent(glwin, g->ctx)) {
      snprintf(errbuf, sizeof(errbuf), "OpenGL: %s", SDL_GetError());
      if (g->ctx) SDL_GL_DestroyContext(g->ctx);
      free(g);
      return NULL;
      }
   gl_GenFramebuffers(1, &g->fbo);
   gl_GenRenderbuffers(1, &g->color);
   gl_GenRenderbuffers(1, &g->depth);
   gl_BindFramebuffer(GL_FRAMEBUFFER, g->fbo);
#ifndef GraphicsGLES
   /* a point is a Unicon pixel; in OpenGL ES the vertex shader says so */
   if (!usdl_gl_es())
      glPointSize((GLfloat)uc_get_scale());
#endif                                  /* GraphicsGLES */
   return g;
}

/*
 * Make g's context current (in this thread) and draw into its window.
 */
static int gl_current_l(struct usdlgl *g)
{
   SDL_Window *target;
   if (g == NULL) return 0;
   if (onewin() && !glone_take()) return 0;
   target = gl_target(g);
   if ((SDL_GL_GetCurrentContext() != g->ctx ||
        SDL_GL_GetCurrentWindow() != target) &&
       !SDL_GL_MakeCurrent(target, g->ctx))
      return 0;
   gl_BindFramebuffer(GL_FRAMEBUFFER, g->fbo);
   return 1;
}

/*
 * Size the framebuffer for a w x h window (its contents are then
 * undefined): 2 if the size changed, 1 if it was already that size, 0 on
 * failure.  It has the display's resolution: scale x scale pixels per
 * Unicon pixel, as the canvas does.
 */
static int gl_storage_l(struct usdlgl *g, int w, int h);

static int gl_size_l(struct usdlgl *g, int w, int h)
{
   int s = uc_get_scale();

   if (w < 1) w = 1;
   if (h < 1) h = 1;
   w *= s;
   h *= s;
   if (!usdl_gl_current(g)) return 0;
   if (w == g->w && h == g->h) return 1;   /* already: 1; resized: 2 */
   return gl_storage_l(g, w, h) ? 2 : 0;
}

/*
 * Give g's framebuffer, which is bound, w x h device pixels to draw in.
 */
static int gl_storage_l(struct usdlgl *g, int w, int h)
{
   unsigned int *nb;

   gl_BindRenderbuffer(GL_RENDERBUFFER, g->color);
   gl_RenderbufferStorage(GL_RENDERBUFFER, GL_RGBA8, w, h);
   gl_BindRenderbuffer(GL_RENDERBUFFER, g->depth);
   gl_RenderbufferStorage(GL_RENDERBUFFER, GL_DEPTH_COMPONENT24, w, h);
   gl_BindRenderbuffer(GL_RENDERBUFFER, 0);
   gl_FramebufferRenderbuffer(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0,
                              GL_RENDERBUFFER, g->color);
   gl_FramebufferRenderbuffer(GL_FRAMEBUFFER, GL_DEPTH_ATTACHMENT,
                              GL_RENDERBUFFER, g->depth);
   if (gl_CheckFramebufferStatus(GL_FRAMEBUFFER) != GL_FRAMEBUFFER_COMPLETE) {
      snprintf(errbuf, sizeof(errbuf), "OpenGL: incomplete framebuffer");
      return 0;
      }
   /*
    * Size the read-back buffer only once the framebuffer is good, so buf
    * always holds at least g->w x g->h pixels.  If it cannot grow, drop
    * it: gl_show_l refuses a NULL buf.
    */
   if ((nb = realloc(g->buf, (size_t)w * h * sizeof(unsigned int))) == NULL) {
      free(g->buf);
      g->buf = NULL;
      g->w = g->h = 0;
      return 0;
      }
   g->buf = nb;
   g->w = w;
   g->h = h;
   return 1;
}

/*
 * Copy the frame in the read framebuffer into canvas c at (x,y).
 */
static void gl_read_l(struct usdlgl *g, struct ucanvas *c, int x, int y)
{
   GLint align, rowlen;

   glGetIntegerv(GL_PACK_ALIGNMENT, &align);
   glGetIntegerv(GL_PACK_ROW_LENGTH, &rowlen);
   glPixelStorei(GL_PACK_ALIGNMENT, 4);
   glPixelStorei(GL_PACK_ROW_LENGTH, 0);
   glReadPixels(0, 0, g->w, g->h, glreadfmt, glreadtype, g->buf);
   if (glreadfmt == GL_RGBA)
      glrgba(g->buf, g->buf, (size_t)g->w * g->h, 1);
   glPixelStorei(GL_PACK_ALIGNMENT, align);
   glPixelStorei(GL_PACK_ROW_LENGTH, rowlen);
   if (c->scale == uc_get_scale())
      uc_put_device_rgb(c, x * c->scale, y * c->scale, g->w, g->h, g->buf,
                        g->w, 1);
   else if (uc_get_scale() == 1)
      uc_put_rgb(c, x, y, g->w, g->h, g->buf, g->w, 1);
}

/*
 * Copy the rendered frame into canvas c at (x,y).
 */
static int gl_show_l(struct usdlgl *g, struct ucanvas *c, int x, int y)
{
   if (c == NULL || g->buf == NULL || !usdl_gl_current(g)) return 0;
   gl_read_l(g, c, x, y);
   g->stale = 0;
   return 1;
}

/*
 * Bring the canvas of a window showing frames up to date.  This thread
 * may not have g's context, so glread reads the frame.  The window shows
 * the same pixels, so the canvas is not dirty.
 */
static int gl_refresh_l(struct usdlgl *g, struct ucanvas *c)
{
   int ok;
   struct glkeep keep;
   if (c == NULL || g->buf == NULL || !g->stale) return 0;
   /* in the phone window model a thread that has not the one context
      gets the frame when the canvas is next shown */
   if (onewin() && (glbackground || !glone_take())) return 0;
   {
   GLSAVE;
   ok = SDL_GL_MakeCurrent(glwin, glread);
   if (ok) {
      if (onewin())
         glkeep_l(&keep);
      gl_BindFramebuffer(GL_FRAMEBUFFER, glreadfbo);
      gl_FramebufferRenderbuffer(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0,
                                 GL_RENDERBUFFER, g->color);
      gl_read_l(g, c, 0, 0);
      /* let go of g's storage, which g may delete in its own context */
      gl_FramebufferRenderbuffer(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0,
                                 GL_RENDERBUFFER, 0);
      c->dirty = 0;
      g->stale = 0;
      if (onewin())
         glback_l(&keep);
      }
   GLRESTORE;
   }
   return ok;
}

/*
 * Show the finished frame of g, which draws for uw, straight in uw's
 * window; 0 if that cannot be done here, and the frame must be read back.
 * g's context must be current in this thread.
 */
static int gl_swap_l(struct usdlgl *g, struct usdlwin *uw)
{
   GLboolean scissor;

   if (g == NULL || uw == NULL || g->uw != uw || !uw->direct || offmain() ||
       g->buf == NULL || SDL_GL_GetCurrentContext() != g->ctx)
      return 0;
   if (SDL_GL_GetCurrentWindow() != uw->win &&
       !SDL_GL_MakeCurrent(uw->win, g->ctx))
      return 0;
   if (glbackground) {                  /* shown when it may be */
      g->stale = 1;
      uw->glfull = 1;
      uw->redraw = 1;
      return 1;
      }
   if (inners != NULL) {
      int again = uw->framed;           /* the others are not to wait for */

      g->stale = 1;
      uw->glfull = 1;
      uw->redraw = 0;
      uw->framed = 1;
      appdirty = 1;
      if (again || app_round_l())
         app_compose_l();
      uw->last_present = SDL_GetTicks();
      return 1;
      }
   scissor = glIsEnabled(GL_SCISSOR_TEST);
   if (scissor) glDisable(GL_SCISSOR_TEST);
   gl_BindFramebuffer(GL_READ_FRAMEBUFFER, g->fbo);
   gl_blit_l(uw, g->w, g->h, uc_get_scale(), 0, NULL, 0);
   gl_BindFramebuffer(GL_FRAMEBUFFER, g->fbo);
   if (scissor) glEnable(GL_SCISSOR_TEST);
   g->stale = 1;
   uw->glfull = 1;                      /* the texture is old too */
   uw->redraw = 0;
   if (onewin())
      uw->last_present = SDL_GetTicks();   /* see gl_later_l() */
   return 1;
}

/*
 * What g has drawn for uw is a part of a frame.  A phone shows no window
 * more often than its display's refresh and stops the program at each
 * showing until then, so in the phone window model the part is shown
 * by present_l(), like 2D drawing, if another was shown just before.
 * Returns 0 if it is to be shown now.
 */
static int gl_later_l(struct usdlgl *g, struct usdlwin *uw)
{
   if (!onewin() || g == NULL || uw == NULL || g->uw != uw || g->buf == NULL ||
       SDL_GetTicks() - uw->last_present >= 30)
      return 0;
   g->stale = 1;
   uw->glfull = 1;
   uw->redraw = 1;
   return 1;
}

/*
 * Can uw be shown with panes?  Not with other windows in the one window:
 * app_compose_l() takes its canvas alone.
 */
static int gl_panes_l(struct usdlwin *uw)
{
   return inners == NULL || (uw != appuw && !uw->inner);
}

/*
 * The finished frame of g, of a subwindow, is to be shown over the canvas
 * of uw, its top-level window, from where it is; 0 if that cannot be done
 * here, and the frame must be read back.  g's context must be current in
 * this thread.
 */
static int gl_keep_l(struct usdlgl *g, struct usdlwin *uw)
{
   if (g == NULL || g->buf == NULL || offmain() || !gl_panes_l(uw) ||
       SDL_GL_GetCurrentContext() != g->ctx || !gl_convert_l(uw))
      return 0;
   glFlush();                           /* another context will read it */
   g->stale = 1;
   uw->redraw = 1;
   return 1;
}

/*
 * ropengl.ri's view of the framebuffer is in Unicon pixels; these scale
 * its viewport, line widths and pixel reads to the display's resolution.
 */
void usdl_gl_viewport(int x, int y, int w, int h)
{
   int s = uc_get_scale();
   glViewport(x * s, y * s, w * s, h * s);
}

/* x, y, w, h are already framebuffer pixels */
void usdl_gl_device_viewport(int x, int y, int w, int h)
{
   glViewport(x, y, w, h);
}

void usdl_gl_linewidth(double w)
{
   w *= uc_get_scale();
#ifdef __APPLE__
   /* a forward compatible context has no lines wider than 1 */
   if (w > 1.0) w = 1.0;
#endif                                  /* __APPLE__ */
   glLineWidth((GLfloat)w);
}

/*
 * An OpenGL function by name, for the shader-based renderer.  A context
 * is current whenever a 3D window exists.
 */
usdl_glproc usdl_gl_proc(const char *name)
{
   return (usdl_glproc)SDL_GL_GetProcAddress(name);
}

/*
 * Read Unicon pixels: the middle device pixel of each.  OpenGL ES reads
 * the four bytes of a pixel and never three, so GL_RGB is read as
 * GL_RGBA there, and the rows of the answer are packed.
 */
void usdl_gl_readpixels(int x, int y, int w, int h, unsigned int format,
                        unsigned int type, void *data)
{
   int s = uc_get_scale(), n, m, i, j, k;
   int rgb = (usdl_gl_es() && format == GL_RGB && type == GL_UNSIGNED_BYTE);
   GLint align;
   unsigned char *big, *out = data;

   if ((s == 1 && !rgb) || type != GL_UNSIGNED_BYTE ||
       (format != GL_RGB && format != GL_RGBA)) {
      glReadPixels(x, y, w, h, format, type, data);
      return;
      }
   n = (format == GL_RGBA) ? 4 : 3;
   m = rgb ? 4 : n;
   if ((big = malloc((size_t)w * s * h * s * m)) == NULL) return;
   glGetIntegerv(GL_PACK_ALIGNMENT, &align);
   glPixelStorei(GL_PACK_ALIGNMENT, 1);
   glReadPixels(x * s, y * s, w * s, h * s, rgb ? GL_RGBA : format, type,
                big);
   glPixelStorei(GL_PACK_ALIGNMENT, align);
   for (j = 0; j < h; j++)
      for (i = 0; i < w; i++) {
         unsigned char *p = big +
            ((size_t)(j * s + s / 2) * w * s + (size_t)i * s + s / 2) * m;
         for (k = 0; k < n; k++)
            *out++ = p[k];
         }
   free(big);
}

static void gl_close_l(struct usdlgl *g)
{
   if (g == NULL) return;
   if (g->uw) {
      g->uw->gl = NULL;
      g->uw = NULL;
      }
   if (onewin()) {
      struct usdlgl **pp;
      for (pp = &glcanvases; *pp; pp = &(*pp)->next)
         if (*pp == g) { *pp = g->next; break; }
      if (glone_take()) {
         gl_BindFramebuffer(GL_FRAMEBUFFER, 0);
         gl_DeleteFramebuffers(1, &g->fbo);
         gl_DeleteRenderbuffers(1, &g->color);
         gl_DeleteRenderbuffers(1, &g->depth);
         }
      free(g->buf);
      free(g);
      return;
      }
   if (SDL_GL_MakeCurrent(glwin, g->ctx)) {
      gl_BindFramebuffer(GL_FRAMEBUFFER, 0);
      gl_DeleteFramebuffers(1, &g->fbo);
      gl_DeleteRenderbuffers(1, &g->color);
      gl_DeleteRenderbuffers(1, &g->depth);
      }
   SDL_GL_MakeCurrent(glwin, glroot);
   SDL_GL_DestroyContext(g->ctx);
   free(g->buf);
   free(g);
}

/*
 * open_l() in the phone window model.  While a window is open, others are
 * windows in it (inner_open_l()).  The first open() makes the one
 * window, unless a hidden 3D window had it made already (glsetup()):
 * then that window is taken over.  It is an OpenGL window for 2D too:
 * a renderer of SDL's would be a second context on it.  No text input
 * is started, which would bring up a phone's keyboard; the keys of a
 * keyboard are reported all the same (key_event()).
 */
static struct usdlwin *app_open_l(char *title, int x, int y, int w, int h,
                                  int flags, void *owner)
{
   struct usdlwin *uw;

   if (w < 1) w = 1;
   if (h < 1) h = 1;
   if (appuw != NULL && (appuw->owner != NULL || appuw->closing ||
                         inners != NULL))
      return inner_open_l(title, x, y, w, h, flags, owner);
   if (appuw == NULL) {
      if (!app_make_l(title, w, h, flags))
         return NULL;
      }
   else {
      if (!glone_take()) {
         snprintf(errbuf, sizeof(errbuf),
                  "another thread is drawing with OpenGL");
         return NULL;
         }
#ifdef PhoneSystem
      /* changing the window makes SDL look at the hint */
      app_orient_l(w, h, flags);
      if (!(flags & USDL_RESIZABLE))
         SDL_SetWindowResizable(appuw->win, true);
#endif                                  /* PhoneSystem */
      SDL_SetWindowResizable(appuw->win,
                             (flags & USDL_RESIZABLE) ? true : false);
      SDL_SetWindowBordered(appuw->win,
                            (flags & USDL_BORDERLESS) ? false : true);
      SDL_SetWindowMinimumSize(appuw->win, 0, 0);
      SDL_SetWindowSize(appuw->win, w * winunit, h * winunit);
      }
   uw = appuw;
   uw->state = USDL_STATE_NORMAL;
   SDL_SetPointerProperty(SDL_GetWindowProperties(uw->win), OWNER_PROP, uw);
   uw->owner = owner;
   uw->cursor = 0;
   uw->wheel = 0;
   uw->last_present = 0;
   uw->redraw = 1;
   uw->glfull = 1;
   uw->next = windows;
   windows = uw;
   place_l(uw, x, y, flags);
   if (!(flags & USDL_HIDDEN)) {
      if (flags & USDL_MAXIMIZED) SDL_MaximizeWindow(uw->win);
      if (flags & USDL_MINIMIZED) SDL_MinimizeWindow(uw->win);
      }
   SDL_SyncWindow(uw->win);
   app_metrics_l();
   return uw;
}

/*
 * close_l() of the one window, which is off the list of windows.  The
 * SDL window and the context stay for the next open(), black for now
 * and hidden where a window can be: a phone gives a program no second
 * window, and the open 3D windows draw with the context.
 */
static void app_close_l(struct usdlwin *uw)
{
   SDL_ClearProperty(SDL_GetWindowProperties(uw->win), OWNER_PROP);
   uw->owner = NULL;
   uw->closing = 0;
   if (uw->full)
      set_fullscreen_l(uw, 0);
   inner_leave(uw);
   if (inners != NULL) {                /* those in it are still there */
      appdirty = 1;
      app_shown_l();
      return;
      }
   app_black_l();
}

/*
 * Show nothing in the one window, for now.
 */
static void app_black_l(void)
{
   GLfloat cc[4];
   GLboolean cm[4];
   GLint draw;

   if (!glbackground && glone_take()) {
      glGetIntegerv(GL_DRAW_FRAMEBUFFER_BINDING, &draw);
      glGetFloatv(GL_COLOR_CLEAR_VALUE, cc);
      glGetBooleanv(GL_COLOR_WRITEMASK, cm);
      gl_BindFramebuffer(GL_DRAW_FRAMEBUFFER, (GLuint)SDL_GetNumberProperty(
         SDL_GetWindowProperties(appuw->win),
         SDL_PROP_WINDOW_UIKIT_OPENGL_FRAMEBUFFER_NUMBER, 0));
      glClearColor(0, 0, 0, 1);
      glColorMask(GL_TRUE, GL_TRUE, GL_TRUE, GL_TRUE);
      glClear(GL_COLOR_BUFFER_BIT);
      glColorMask(cm[0], cm[1], cm[2], cm[3]);
      glClearColor(cc[0], cc[1], cc[2], cc[3]);
      gl_frame_l(appuw);
      gl_BindFramebuffer(GL_DRAW_FRAMEBUFFER, (GLuint)draw);
      }
#ifndef PhoneSystem
   SDL_HideWindow(appuw->win);
#endif                                  /* PhoneSystem */
}

/*
 * The one context is a new one, and every object of the old one is
 * gone: make this file's again.  The frames that were drawn are lost;
 * glgen tells the renderer, which makes its own objects again and draws
 * the windows anew (usdl_gl_generation()).
 */
static void gl_renew_l(void)
{
   struct usdlwin *uw;
   struct usdlgl *g;
   int w, h;

   glgen++;
   glholder = SDL_GetCurrentThreadID();
   glshowfbo = 0;
   gl_GenFramebuffers(1, &glshowfbo);
   glreadfbo = glshowfbo;
   appuw->gltex = 0;
   appuw->gltw = appuw->glth = 0;
   appuw->glfull = 1;
   appuw->redraw = 1;
   for (uw = inners; uw != NULL; uw = uw->over) {
      uw->gltex = uw->bartex = 0;
      uw->gltw = uw->glth = 0;
      uw->glfull = uw->redraw = uw->barold = 1;
      }
   for (g = glcanvases; g; g = g->next) {
      w = g->w;
      h = g->h;
      g->w = g->h = 0;
      g->stale = 0;
      g->ctx = glroot;
      gl_GenFramebuffers(1, &g->fbo);
      gl_GenRenderbuffers(1, &g->color);
      gl_GenRenderbuffers(1, &g->depth);
      gl_BindFramebuffer(GL_FRAMEBUFFER, g->fbo);
      if (w > 0 && h > 0)
         gl_storage_l(g, w, h);
#ifndef GraphicsGLES
      if (!usdl_gl_es())
         glPointSize((GLfloat)uc_get_scale());
#endif                                  /* GraphicsGLES */
      }
   gl_vsync();
}

/*
 * The system took the context while the program was in the background
 * (Android), and SDL has made another, which is current here.
 */
static void gl_reset_l(void)
{
   SDL_GLContext c;

   gllost = 0;
   if (glroot == NULL || (c = SDL_GL_GetCurrentContext()) == NULL)
      return;
   glroot = glshow = glread = c;
   gl_renew_l();
}

/*
 * usdl_gl_frame() - a 3D window has finished a frame.  UNICON_GLLOSE=n
 * takes the one context away after the nth frame, to try what
 * gl_reset_l() does: the context and all its objects are deleted and
 * another is made.  As on a phone, that happens where events are
 * handled next (background_wait_l()).
 */
void usdl_gl_frame(void)
{
   static int lose = -1, frames;
   char *e;

   if (!onewin() || lose == 0)
      return;
   LOCK();
   if (lose < 0) {
      e = getenv("UNICON_GLLOSE");
      lose = (e != NULL) ? atoi(e) : 0;
      if (lose < 0) lose = 0;
      }
   if (lose > 0 && ++frames == lose)
      gllosing = 1;
   UNLOCK();
}

/* take the context away now, if UNICON_GLLOSE said so; 1 if it was */
static int gl_lose_l(void)
{
   if (!gllosing || glroot == NULL || !glone_take())
      return 0;
   gllosing = 0;
   SDL_GL_MakeCurrent(glwin, NULL);
   SDL_GL_DestroyContext(glroot);
   glattributes();
   glroot = glshow = glread = SDL_GL_CreateContext(glwin);
   if (glroot == NULL || !SDL_GL_MakeCurrent(glwin, glroot)) {
      fprintf(stderr, "UNICON_GLLOSE: no new OpenGL context: %s\n",
              SDL_GetError());
      exit(1);
      }
   gl_renew_l();
   return 1;
}

/*
 * usdl_gl_generation() - changes when the objects of every 3D window
 * were lost with their context.
 */
int usdl_gl_generation(void)
{
   return glgen;
}

/*
 * usdl_gl_one() - is one OpenGL context all there is, for every window?
 */
int usdl_gl_one(void)
{
   return onewin();
}

/*
 * A phone's system sends these events while it does what they say, so
 * they are acted on at once, not when the program next asks for events.
 * In the background nothing may be drawn with OpenGL (iOS ends a program
 * that does): what was drawn is finished, glbackground holds frames and
 * canvases back, and the thread that handles events waits until the
 * program is in the foreground again, or is told to end
 * (background_wait_l()), where SDL does not make it wait itself, as it
 * does on Android.  There SDL may find the context gone afterwards, and
 * makes another before it says so.
 */
static bool SDLCALL app_watch(void *userdata, SDL_Event *e)
{
   (void)userdata;
   if (e->type == SDL_EVENT_DID_ENTER_BACKGROUND) {
      if (glholder != 0 && glholder == SDL_GetCurrentThreadID())
         glFinish();
      glbackground = 1;
      }
   else if (e->type == SDL_EVENT_WILL_ENTER_FOREGROUND) {
      glbackground = 0;
      if (appuw != NULL)
         appuw->redraw = 1;
      if (inners != NULL)
         appdirty = 1;
      }
   else if (e->type == SDL_EVENT_RENDER_DEVICE_RESET)
      gllost = (appuw != NULL);
   else if (e->type == SDL_EVENT_TERMINATING)
      glquit = 1;
   return true;
}

int usdl_gl_setup(void)
{
   int r;
   LOCK();
   r = gl_setup_l();
   UNLOCK();
   return r;
}

/*
 * Can this thread open a 3D window?  Only the main thread can make the
 * first one where SDL wants its windows made there.
 */
int usdl_gl_ready(void)
{
   int r;
   LOCK();
   r = glwin != NULL || !offmain();
   UNLOCK();
   return r;
}

struct usdlgl *usdl_gl_open(void)
{
   struct usdlgl *r;
   LOCK();
   r = gl_open_l();
   UNLOCK();
   return r;
}

int usdl_gl_current(struct usdlgl *g)
{
   int r;
   LOCK();
   r = gl_current_l(g);
   UNLOCK();
   return r;
}

/*
 * Another thread goes on running Unicon code: release the context that
 * is current here, leaving it and its window in baton[0] and baton[1]
 * for usdl_gl_resume() in that thread.  0 if none is current.
 */
int usdl_gl_release(void **baton)
{
   baton[0] = SDL_GL_GetCurrentContext();
   if (baton[0] == NULL)
      return 0;
   baton[1] = SDL_GL_GetCurrentWindow();
   LOCK();
   SDL_GL_MakeCurrent(NULL, NULL);
   if (onewin())
      glholder = GLNOTHREAD;            /* and no other thread takes it */
   UNLOCK();
   return 1;
}

int usdl_gl_resume(void **baton)
{
   int r;
   LOCK();
   r = SDL_GL_MakeCurrent((SDL_Window *)baton[1], (SDL_GLContext)baton[0]);
   if (r && onewin())
      glholder = SDL_GetCurrentThreadID();
   UNLOCK();
   return r;
}

int usdl_gl_size(struct usdlgl *g, int w, int h)
{
   int r;
   LOCK();
   r = gl_size_l(g, w, h);
   UNLOCK();
   return r;
}

int usdl_gl_show(struct usdlgl *g, struct ucanvas *c, int x, int y)
{
   int r;
   LOCK();
   r = gl_show_l(g, c, x, y);
   UNLOCK();
   return r;
}

int usdl_gl_swap(struct usdlgl *g, struct usdlwin *win)
{
   int r = 0;
   LOCK();
   if (is_open(win))
      r = gl_swap_l(g, win);
   UNLOCK();
   return r;
}

int usdl_gl_later(struct usdlgl *g, struct usdlwin *win)
{
   int r;
   LOCK();
   r = is_open(win) && gl_later_l(g, win);
   UNLOCK();
   return r;
}

int usdl_gl_keep(struct usdlgl *g, struct usdlwin *top)
{
   int r = 0;
   LOCK();
   if (is_open(top))
      r = gl_keep_l(g, top);
   UNLOCK();
   return r;
}

int usdl_gl_panes(struct usdlwin *top)
{
   int r;
   LOCK();
   r = is_open(top) && gl_panes_l(top);
   UNLOCK();
   return r;
}

int usdl_gl_stale(struct usdlgl *g)
{
   return g != NULL && g->stale;
}

int usdl_gl_refresh(struct usdlgl *g, struct ucanvas *c)
{
   int r;
   LOCK();
   r = g && gl_refresh_l(g, c);
   UNLOCK();
   return r;
}

int usdl_gl_attach(struct usdlgl *g, struct usdlwin *win)
{
   int r = 0;
   LOCK();
   if (is_open(win))
      r = gl_attach_l(g, win);
   UNLOCK();
   return r;
}

void usdl_gl_close(struct usdlgl *g)
{
   LOCK();
   gl_close_l(g);
   UNLOCK();
}
#endif                                  /* Graphics3D && HAVE_LIBGL */

/*
 * ------------------------------------------------------------------
 * The entry points.  Unicon threads may use windows concurrently, so
 * each takes one (recursive) lock around its use of SDL and of this
 * file's state.  A thread may still hold a window another thread has
 * just closed (and freed): such a call does nothing (and leaves its
 * result arguments alone).
 * ------------------------------------------------------------------
 */

int usdl_init(void)
{
   int r;
   LOCK();
   r = init_l();
   UNLOCK();
   return r;
}

void usdl_display_size(int *w, int *h)
{
   LOCK();
   display_size_l(w, h);
   UNLOCK();
}

int usdl_dpi(struct usdlwin *win)
{
   int r;
   LOCK();
   r = dpi_l(is_open(win) ? win : NULL);
   UNLOCK();
   return r;
}

struct usdlwin *usdl_open(char *title, int x, int y, int w, int h, int flags, void *owner)
{
   struct usdlwin *r;
   LOCK();
   r = open_l(title, x, y, w, h, flags, owner);
   UNLOCK();
   return r;
}

void usdl_close(struct usdlwin *win)
{
   LOCK();
   if (is_open(win))
      close_l(win);
   UNLOCK();
}

void usdl_set_title(struct usdlwin *win, char *title)
{
   LOCK();
   if (is_open(win))
      set_title_l(win, title);
   UNLOCK();
}

void usdl_set_icon(struct usdlwin *win, struct ucanvas *c)
{
   LOCK();
   if (is_open(win))
      set_icon_l(win, c);
   UNLOCK();
}

void usdl_set_position(struct usdlwin *win, int x, int y)
{
   LOCK();
   if (is_open(win))
      set_position_l(win, x, y);
   UNLOCK();
}

void usdl_get_position(struct usdlwin *win, int *x, int *y)
{
   LOCK();
   if (is_open(win))
      get_position_l(win, x, y);
   UNLOCK();
}

void usdl_set_size(struct usdlwin *win, int w, int h)
{
   LOCK();
   if (is_open(win))
      set_size_l(win, w, h);
   UNLOCK();
}

void usdl_get_size(struct usdlwin *win, int *w, int *h)
{
   LOCK();
   if (is_open(win))
      get_size_l(win, w, h);
   UNLOCK();
}

void usdl_set_resizable(struct usdlwin *win, int on)
{
   LOCK();
   if (is_open(win))
      set_resizable_l(win, on);
   UNLOCK();
}

void usdl_set_fullscreen(struct usdlwin *win, int on)
{
   LOCK();
   if (is_open(win))
      set_fullscreen_l(win, on);
   UNLOCK();
}

/*
 * The edges of the part of a window that is clear of notches and of the
 * system's controls; 0 if that is all of it.
 */
int usdl_safe_area(struct usdlwin *win, int *left, int *top, int *right,
                   int *bottom)
{
   int r = 0;
   LOCK();
   if (win != NULL && win == appuw && win->full) {
      *left = appsafe.x;
      *top = appsafe.y;
      *right = appsafe.x + appsafe.w;
      *bottom = appsafe.y + appsafe.h;
      r = 1;
      }
   UNLOCK();
   return r;
}

void usdl_set_min_size(struct usdlwin *win, int w, int h)
{
   LOCK();
   if (is_open(win))
      set_min_size_l(win, w, h);
   UNLOCK();
}

void usdl_show(struct usdlwin *win)
{
   LOCK();
   if (is_open(win))
      show_l(win);
   UNLOCK();
}

void usdl_hide(struct usdlwin *win)
{
   LOCK();
   if (is_open(win))
      hide_l(win);
   UNLOCK();
}

void usdl_raise(struct usdlwin *win)
{
   LOCK();
   if (is_open(win))
      raise_l(win);
   UNLOCK();
}

void usdl_minimize(struct usdlwin *win)
{
   LOCK();
   if (is_open(win))
      minimize_l(win);
   UNLOCK();
}

void usdl_maximize(struct usdlwin *win)
{
   LOCK();
   if (is_open(win))
      maximize_l(win);
   UNLOCK();
}

void usdl_restore(struct usdlwin *win)
{
   LOCK();
   if (is_open(win))
      restore_l(win);
   UNLOCK();
}

int usdl_state(struct usdlwin *win)
{
   int r;
   LOCK();
   r = is_open(win) ? state_l(win) : USDL_STATE_HIDDEN;
   UNLOCK();
   return r;
}

void usdl_sync(struct usdlwin *win)
{
   LOCK();
   if (is_open(win))
      sync_l(win);
   UNLOCK();
}

void usdl_present_locked(struct usdlwin *win, struct ucanvas *c, int force)
{
   if (is_open(win))
      present_l(win, c, force, NULL, 0);
}

void usdl_present_panes_locked(struct usdlwin *win, struct ucanvas *c,
                               int force, struct usdlpane *pane, int npanes)
{
   if (is_open(win))
      present_l(win, c, force, pane, npanes);
}

void usdl_present(struct usdlwin *win, struct ucanvas *c, int force)
{
   LOCK();
   if (is_open(win))
      present_l(win, c, force, NULL, 0);
   UNLOCK();
}

void usdl_set_cursor(struct usdlwin *win, int shape)
{
   LOCK();
   if (is_open(win))
      set_cursor_l(win, shape);
   UNLOCK();
}

void usdl_warp_pointer(struct usdlwin *win, int x, int y)
{
   LOCK();
   if (is_open(win))
      warp_pointer_l(win, x, y);
   UNLOCK();
}

int usdl_pointer(struct usdlwin *win, int *x, int *y)
{
   int r;
   LOCK();
   r = is_open(win) ? pointer_l(win, x, y) : 0;
   UNLOCK();
   return r;
}

void usdl_global_pointer(int *x, int *y)
{
   LOCK();
   global_pointer_l(x, y);
   UNLOCK();
}

char *usdl_get_clipboard(void)
{
   char *r;
   LOCK();
   r = get_clipboard_l();
   UNLOCK();
   return r;
}

int usdl_set_clipboard(char *s, int len)
{
   int r;
   LOCK();
   r = set_clipboard_l(s, len);
   UNLOCK();
   return r;
}

int usdl_poll(struct usdl_event *ev)
{
   int r;
   LOCK();
   r = poll_l(ev);
   UNLOCK();
   return r;
}

#endif                                  /* SDLGraphics */

#ifndef SDLGraphics
#pragma GCC diagnostic push
#pragma GCC diagnostic ignored "-Wunused-variable"
  static char x;
#pragma GCC diagnostic pop
#endif                                  /* !SDLGraphics */
