/*
 * main.c -- the host program of a packaged Unicon program: an app on
 *  Android or iOS, or a plain program on a desktop system.
 *
 * A packaged program is a directory, as unicon -package writes: the program's
 * icode file, the files it opens, and the list of both, unicon.assets:
 *
 *    unicon-assets 1 <stamp>
 *    <icode file>
 *    <file>
 *    ...
 *
 * The host makes that directory the current one, loads the icode file
 * into libunicon, calls main() and ends the process with the program's
 * exit status.  Where the files are depends on the system:
 *
 *    Android   in the APK, as assets.  They are copied to the app's
 *              internal storage when the list there differs from the
 *              one in the APK, in place of those that the list there
 *              names, so the program opens them as ordinary files.
 *    iOS       in the directory package of the app bundle, read in place.
 *    desktop   in the directory named by the first argument (default:
 *              the current one).  With a second argument the files are
 *              first copied to that directory, as on Android.  Further
 *              arguments go to the program.
 *
 * On a phone the host also gives the program a place for temporary
 * files (TMPDIR), one for the files it writes (UNICON_APPDATA) and one
 * for pictures that the user is to have (UNICON_PICTURES).  It keeps the
 * end of standard output and standard error in the file output.txt.  On
 * Android it sends both to the system log, since they are discarded
 * there, and runs the program on a thread of its own, whose C stack has
 * HostStackSize bytes: the thread SDL calls main() on has the 1 MB of a
 * Java thread.  On iOS the program runs on the app's main thread, whose
 * stack size the app's link sets, an app that ends with an error shows
 * what the program wrote last, and UNICON_FONTS names the app's fonts.
 *
 * Compiled with UseSDL the host's main() is the one SDL calls
 * (SDL_main); on a phone that is required.  Without UseSDL it is a
 * plain C program.
 */

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <errno.h>
#include <fcntl.h>
#include <unistd.h>
#include <sys/stat.h>

#include "unicon.h"

#ifdef UseSDL
#include <SDL3/SDL.h>
#include <SDL3/SDL_main.h>
#endif                                  /* UseSDL */

#ifdef __ANDROID__
#include <android/asset_manager_jni.h>
#include <android/log.h>
#include <jni.h>
#endif                                  /* __ANDROID__ */

#ifdef __APPLE__
#include <TargetConditionals.h>
#if TARGET_OS_IPHONE
#define HostIOS
#endif                                  /* TARGET_OS_IPHONE */
#endif                                  /* __APPLE__ */

#if defined(__ANDROID__) || defined(HostIOS)
#define HostPhone
#include <pthread.h>
#include <sys/ioctl.h>
#endif                                  /* __ANDROID__ || HostIOS */

#define ListName "unicon.assets"
#define ListMagic "unicon-assets 1 "
#define LogTag "unicon"
#define PathSize 4096

#ifndef HostStackSize
#define HostStackSize (64L << 20)       /* address space; used on demand */
#endif                                  /* HostStackSize */

static void fatal(const char *what, const char *name)
{
   fprintf(stderr, "unicon host: %s%s%s\n", what, name ? ": " : "",
      name ? name : "");
   fflush(stderr);
}

/*
 * Packaged files are assets of the app on Android, and ordinary files
 * elsewhere.  A read gives the number of bytes, 0 at the end and a
 * negative number after an error.
 */
#ifdef __ANDROID__
typedef AAsset *source;
#define source_read(s, buf, n) AAsset_read(s, buf, n)
#define source_close(s) AAsset_close(s)

static source source_open(const char *name)
{
   static AAssetManager *assets = NULL;

   if (assets == NULL) {
      JNIEnv *env = SDL_GetAndroidJNIEnv();
      jobject activity = SDL_GetAndroidActivity();
      jmethodID get;
      jobject manager;

      if (env == NULL || activity == NULL)
         return NULL;
      get = (*env)->GetMethodID(env, (*env)->GetObjectClass(env, activity),
         "getAssets", "()Landroid/content/res/AssetManager;");
      manager = (*env)->CallObjectMethod(env, activity, get);
      if (manager == NULL)
         return NULL;
      /* the reference keeps it for the life of the process */
      assets = AAssetManager_fromJava(env,
         (*env)->NewGlobalRef(env, manager));
      }
   return AAssetManager_open(assets, name, AASSET_MODE_STREAMING);
}
#else                                   /* __ANDROID__ */
typedef FILE *source;
#define source_open(name) fopen(name, "rb")
#define source_close(s) fclose(s)

static long source_read(source s, void *buf, size_t n)
{
   n = fread(buf, 1, n, s);
   return (n == 0 && ferror(s)) ? -1 : (long)n;
}
#endif                                  /* __ANDROID__ */

/*
 * The contents of a packaged file as a string, or NULL.
 */
static char *source_text(const char *name)
{
   source s;
   char *text = NULL, *more;
   size_t size = 0, room = 0;
   long n = 1;

   if ((s = source_open(name)) == NULL)
      return NULL;
   while (n > 0) {
      if (room - size < 4096) {
         room = room ? 2 * room : 8192;
         if ((more = realloc(text, room + 1)) == NULL) {
            n = -1;
            break;
            }
         text = more;
         }
      if ((n = source_read(s, text + size, room - size)) > 0)
         size += n;
      }
   source_close(s);
   if (n < 0) {
      free(text);
      return NULL;
      }
   text[size] = '\0';
   return text;
}

/*
 * The contents of an ordinary file as a string, or NULL.
 */
static char *file_text(const char *name)
{
   FILE *f;
   char *text;
   long size;

   if ((f = fopen(name, "rb")) == NULL)
      return NULL;
   fseek(f, 0, SEEK_END);
   size = ftell(f);
   rewind(f);
   if (size < 0 || (text = malloc(size + 1)) == NULL) {
      fclose(f);
      return NULL;
      }
   size = fread(text, 1, size, f);
   text[size] = '\0';
   fclose(f);
   return text;
}

/*
 * Make the directories that the file at path is in.
 */
static int make_parents(char *path)
{
   char *p;

   for (p = path + 1; *p; p++)
      if (*p == '/') {
         *p = '\0';
         if (mkdir(path, 0700) != 0 && errno != EEXIST) {
            *p = '/';
            return 0;
            }
         *p = '/';
         }
   return 1;
}

/*
 * The path of the packaged file name in the directory dest; 0 if there
 * can be no such file: the name is absolute, has a component .. or is
 * too long.
 */
static int file_path(char *path, const char *dest, const char *name)
{
   const char *p;

   for (p = name; p != NULL; p = strchr(p, '/')) {
      if (p > name)
         p++;
      if (*p == '/' || (strncmp(p, "..", 2) == 0 &&
          (p[2] == '/' || p[2] == '\0')))
         return 0;
      }
   return snprintf(path, PathSize, "%s/%s", dest, name) < PathSize;
}

static int copy_file(const char *name, const char *dest)
{
   char path[PathSize], buf[65536];
   source s;
   FILE *f;
   long n;
   int ok = 1;

   if (!file_path(path, dest, name) || (s = source_open(name)) == NULL)
      return 0;
   if (!make_parents(path) || (f = fopen(path, "wb")) == NULL) {
      source_close(s);
      return 0;
      }
   while ((n = source_read(s, buf, sizeof(buf))) > 0)
      if (fwrite(buf, 1, n, f) != (size_t)n)
         break;
   if (n != 0)
      ok = 0;
   source_close(s);
   if (fclose(f) != 0)
      ok = 0;
   return ok;
}

/*
 * The next line of the list at *p, ended in place; NULL at the end.
 */
static char *next_line(char **p)
{
   char *line = *p, *e;

   if (*line == '\0')
      return NULL;
   if ((e = strchr(line, '\n')) != NULL) {
      *e = '\0';
      *p = e + 1;
      if (e > line && e[-1] == '\r')
         e[-1] = '\0';
      }
   else
      *p = line + strlen(line);
   return line;
}

/*
 * Remove from the directory dest the files that the list there names,
 * the directories that are empty then, and the list.
 */
static void remove_files(const char *dest, const char *list)
{
   char path[PathSize], name[PathSize];
   char *text, *p, *line, *e;

   snprintf(path, sizeof(path), "%s/%s", dest, list);
   if ((text = file_text(path)) != NULL) {
      p = text;
      next_line(&p);                    /* the header */
      while ((line = next_line(&p)) != NULL)
         if (*line && file_path(name, dest, line)) {
            remove(name);
            while ((e = strrchr(name + strlen(dest) + 1, '/')) != NULL) {
               *e = '\0';
               if (rmdir(name) != 0)
                  break;
               }
            }
      free(text);
      }
   remove(path);
}

/*
 * Copy the packaged files named by list to the directory dest, unless
 * the list there is the same.  Those of another version of the program
 * are removed first; files that the program wrote stay.  While it copies,
 * the list has the name NewListName, so a copy that did not finish is
 * known the next time, and made again.
 */
#define NewListName ListName ".new"

static int copy_assets(const char *list, const char *dest)
{
   char path[PathSize], newpath[PathSize];
   char *have, *work, *p, *line;
   FILE *f;
   int ok = 1;

   if (!file_path(path, dest, ListName) ||
       !file_path(newpath, dest, NewListName))
      return 0;
   if ((have = file_text(path)) != NULL) {
      int same = strcmp(have, list) == 0;
      free(have);
      if (same)
         return 1;
      }
   remove_files(dest, NewListName);
   remove_files(dest, ListName);
   if (!make_parents(newpath) || (f = fopen(newpath, "wb")) == NULL)
      return 0;
   fputs(list, f);
   if (fclose(f) != 0 || (work = strdup(list)) == NULL)
      return 0;
   p = work;
   next_line(&p);                       /* the header */
   while (ok && (line = next_line(&p)) != NULL)
      if (*line && !copy_file(line, dest)) {
         fatal("cannot copy", line);
         ok = 0;
         }
   free(work);
   return ok && rename(newpath, path) == 0;
}

#ifdef HostPhone
/*
 * Standard output and standard error go to a pipe; a thread writes
 * each line it reads there to the system log, or on iOS to where standard
 * error went, and to output.txt in the directory for the program's data,
 * where the app finds the last lines after an error.
 */
#define OutputSize (64 << 10)
#define OutputKept (16 << 10)

static int log_fd = -1, output_fd = -1;
#ifdef HostIOS
static int console_fd = -1;             /* what standard error was */
#endif                                  /* HostIOS */
static int log_done = 0;

static void log_line(const char *line)
{
   static char kept[OutputKept];
   static size_t size = 0;
   size_t n = strlen(line);
   ssize_t k;

#ifdef __ANDROID__
   __android_log_write(ANDROID_LOG_INFO, LogTag, line);
#else                                   /* __ANDROID__ */
   if (write(console_fd, line, n) != (ssize_t)n ||
       write(console_fd, "\n", 1) != 1)
      errno = 0;                        /* nobody reads it */
#endif                                  /* __ANDROID__ */
   if (output_fd < 0)
      return;
   if (size > OutputSize) {             /* go on with the end of it */
      k = pread(output_fd, kept, sizeof(kept), size - sizeof(kept));
      if (k < 0 || ftruncate(output_fd, 0) != 0 ||
          lseek(output_fd, 0, SEEK_SET) != 0 ||
          write(output_fd, kept, k) != k)
         return;
      size = k;
      }
   if (write(output_fd, line, n) == (ssize_t)n &&
       write(output_fd, "\n", 1) == 1)
      size += n + 1;
}

static void *log_lines(void *arg)
{
   char buf[1024], line[1024];
   size_t have = 0;
   ssize_t n, i;

   while ((n = read(log_fd, buf, sizeof(buf))) > 0 ||
          (n < 0 && errno == EINTR))
      for (i = 0; i < n; i++) {
         if (buf[i] != '\n')
            line[have++] = buf[i] ? buf[i] : ' ';
         if (buf[i] == '\n' || have == sizeof(line) - 1) {
            line[have] = '\0';          /* a long line: in pieces */
            log_line(line);
            have = 0;
            }
         }
   if (have > 0) {
      line[have] = '\0';
      log_line(line);
      }
   __atomic_store_n(&log_done, 1, __ATOMIC_RELEASE);
   return arg;
}

static void log_start(void)
{
   char path[PathSize];
   pthread_t t;
   int p[2];

   if (pipe(p) != 0)
      return;
#ifdef __ANDROID__
   {
   const char *store = SDL_GetAndroidInternalStoragePath();

   if (store != NULL) {
      snprintf(path, sizeof(path), "%s/data", store);
      mkdir(path, 0700);
      snprintf(path, sizeof(path), "%s/data/output.txt", store);
      output_fd = open(path, O_RDWR | O_CREAT | O_TRUNC, 0600);
      }
   }
#else                                   /* __ANDROID__ */
   {
   char *data = SDL_GetPrefPath("unicon", "app");

   if (data != NULL) {
      snprintf(path, sizeof(path), "%soutput.txt", data);
      output_fd = open(path, O_RDWR | O_CREAT | O_TRUNC, 0600);
      SDL_free(data);
      }
   console_fd = dup(2);
   }
#endif                                  /* __ANDROID__ */
   log_fd = p[0];
   if (pthread_create(&t, NULL, log_lines, NULL) != 0) {
      /* nobody would read the pipe, and a full one stops the program */
      log_fd = -1;
      close(p[0]);
      close(p[1]);
      return;
      }
   pthread_detach(t);
   dup2(p[1], 1);
   dup2(p[1], 2);
   close(p[1]);
   setvbuf(stdout, NULL, _IOLBF, 0);
   setvbuf(stderr, NULL, _IONBF, 0);
}

/*
 * Wait until the log has everything: the reader is at the end, or, when
 * a program that this one started still has the pipe open, the pipe has
 * been empty for a moment.
 */
static void log_end(void)
{
   int i, n, idle = 0;

   fflush(NULL);
   if (log_fd < 0)
      return;
   close(1);
   close(2);
   for (i = 0; i < 1000 && idle < 10; i++) {
      if (__atomic_load_n(&log_done, __ATOMIC_ACQUIRE))
         return;
      if (ioctl(log_fd, FIONREAD, &n) == 0 && n > 0)
         idle = 0;
      else
         idle++;
      usleep(10000);
      }
}
#endif                                  /* HostPhone */

#ifdef HostIOS
/*
 * Show the user the end of what a program wrote that ended with an error;
 * the system only takes the app off the screen.  log_end() has been
 * called.
 */
static void show_error(void)
{
   char buf[1500], *p = buf, *q;
   off_t size;
   ssize_t n;

   if (output_fd < 0 || (size = lseek(output_fd, 0, SEEK_END)) <= 0)
      return;
   if (size > (off_t)sizeof(buf) - 1)
      size -= sizeof(buf) - 1;
   else
      size = 0;
   if ((n = pread(output_fd, buf, sizeof(buf) - 1, size)) <= 0)
      return;
   buf[n] = '\0';
   if (size > 0 && (q = strchr(buf, '\n')) != NULL)
      p = q + 1;                        /* from the start of a line */
   SDL_ShowSimpleMessageBox(SDL_MESSAGEBOX_ERROR,
      "The program ended with an error", p, NULL);
}
#endif                                  /* HostIOS */

#ifdef __ANDROID__
/*
 * Tell the system that the app's activity has ended, so that it does
 * not start the activity again when the process is gone.
 */
static void finish_activity(void)
{
   JNIEnv *env = SDL_GetAndroidJNIEnv();
   jobject activity = SDL_GetAndroidActivity();
   jmethodID finish;

   if (env == NULL || activity == NULL)
      return;
   finish = (*env)->GetMethodID(env, (*env)->GetObjectClass(env, activity),
      "finish", "()V");
   if (finish != NULL)
      (*env)->CallVoidMethod(env, activity, finish);
   if ((*env)->ExceptionCheck(env))
      (*env)->ExceptionClear(env);
}

/*
 * The end of the app, from main() or, when something else in the process
 * calls exit(), from there.
 */
static void app_end(void)
{
   static int ended = 0;

   if (__atomic_exchange_n(&ended, 1, __ATOMIC_ACQ_REL))
      return;
   finish_activity();
   log_end();
}
#endif                                  /* __ANDROID__ */

/*
 * Make the directory of the packaged program the current one and
 * return its list, or NULL.  first is the index of the first argument
 * that is the program's.
 */
static char *enter_program(int argc, char **argv, int *first)
{
   char *list;

   *first = argc;
#if defined(__ANDROID__)
   {
   const char *store = SDL_GetAndroidInternalStoragePath();
   const char *cache = SDL_GetAndroidCachePath();
   char dir[PathSize];

   if (store == NULL) {
      fatal("no internal storage", SDL_GetError());
      return NULL;
      }
   if (cache)
      setenv("TMPDIR", cache, 1);
   snprintf(dir, sizeof(dir), "%s/data", store);
   mkdir(dir, 0700);
   setenv("UNICON_APPDATA", dir, 1);
   snprintf(dir, sizeof(dir), "%s/pictures", store);
   mkdir(dir, 0700);
   setenv("UNICON_PICTURES", dir, 1);   /* see Pictures.java */
   if ((list = source_text(ListName)) == NULL) {
      fatal("no list of files in the app", ListName);
      return NULL;
      }
   snprintf(dir, sizeof(dir), "%s/app", store);
   mkdir(dir, 0700);
   if (!copy_assets(list, dir) || chdir(dir) != 0) {
      fatal("cannot copy the app's files to", dir);
      return NULL;
      }
   }
#elif defined(HostIOS)
   {
   const char *base = SDL_GetBasePath();
   const char *pictures = SDL_GetUserFolder(SDL_FOLDER_DOCUMENTS);
   char *data = SDL_GetPrefPath("unicon", "app");
   char fonts[PathSize];

   if (base == NULL || chdir(base) != 0 || chdir("package") != 0) {
      fatal("cannot enter the app bundle", SDL_GetError());
      return NULL;
      }
   if (data)
      setenv("UNICON_APPDATA", data, 1);
   snprintf(fonts, sizeof(fonts), "%spackage/fonts", base);
   setenv("UNICON_FONTS", fonts, 1);
   if (pictures)                        /* the app's folder in Files */
      setenv("UNICON_PICTURES", pictures, 1);
   if ((list = file_text(ListName)) == NULL) {
      fatal("no list of files in the app", ListName);
      return NULL;
      }
   }
#else                                   /* desktop */
   char copy[PathSize] = "";

   /* the second argument is relative to the directory before the first */
   if (argc > 2 && argv[2][0] != '\0') {
      if (argv[2][0] != '/' && getcwd(copy, sizeof(copy) - 1) != NULL)
         strcat(copy, "/");
      if (strlen(copy) + strlen(argv[2]) >= sizeof(copy)) {
         fatal("too long", argv[2]);
         return NULL;
         }
      strcat(copy, argv[2]);
      }
   if (argc > 1 && chdir(argv[1]) != 0) {
      fatal("cannot enter", argv[1]);
      return NULL;
      }
   if ((list = source_text(ListName)) == NULL) {
      fatal("not a packaged program, no file", ListName);
      return NULL;
      }
   if (copy[0] != '\0') {
      mkdir(copy, 0700);
      if (!copy_assets(list, copy) || chdir(copy) != 0) {
         fatal("cannot copy the program's files to", argv[2]);
         return NULL;
         }
      }
   *first = (argc > 3) ? 3 : argc;
#endif                                  /* desktop */
   return list;
}

/*
 * Load and run the program; returns the process's exit status.
 */
static int run_program(int argc, char **argv)
{
   unicon_options opts = {0};
   unicon_program prog;
   unicon_value *items, args, r = NULL;
   char *list, *p, *header, *icode;
   int first, i, st;

   if ((list = enter_program(argc, argv, &first)) == NULL)
      return 2;
   p = list;
   header = next_line(&p);
   icode = next_line(&p);
   if (header == NULL || strncmp(header, ListMagic, strlen(ListMagic)) != 0 ||
       icode == NULL || *icode == '\0') {
      fatal("unknown list format in", ListName);
      return 2;
      }

   opts.progname = icode;
   if (unicon_init(&opts) != UNICON_OK) {
      fatal("cannot start the run-time system", unicon_errortext());
      return 2;
      }
   if ((prog = unicon_load(icode)) == NULL) {
      fatal(unicon_errortext(), icode);
      return 2;
      }
   items = malloc((argc - first + 1) * sizeof(unicon_value));
   for (i = first; i < argc; i++)
      items[i - first] = unicon_string(argv[i]);
   args = unicon_list(items, argc - first);
   st = unicon_call(unicon_proc(prog, "main"), &args, 1, &r);
   switch (st) {
      case UNICON_EXIT:  return unicon_exitstatus();
      case UNICON_ERROR: return 1;
      default:           return 0;
      }
}

#ifdef __ANDROID__
struct host_args {
   int argc;
   char **argv;
   int status;
   };

static void *host_thread(void *p)
{
   struct host_args *a = p;

   a->status = run_program(a->argc, a->argv);
   return NULL;
}

/*
 * Run the program on a thread with a large C stack.  SDL's video and
 * events then belong to that thread, the first to use them.
 */
static int run_on_thread(int argc, char **argv)
{
   struct host_args a;
   pthread_attr_t attr;
   pthread_t t;

   if (HostStackSize == 0)              /* stay on the caller's thread */
      return run_program(argc, argv);
   a.argc = argc;
   a.argv = argv;
   pthread_attr_init(&attr);
   if (pthread_attr_setstacksize(&attr, HostStackSize) != 0 ||
       pthread_create(&t, &attr, host_thread, &a) != 0)
      return run_program(argc, argv);
   pthread_join(t, NULL);
   return a.status;
}
#endif                                  /* __ANDROID__ */

int main(int argc, char *argv[])
{
   int status;

#ifdef HostPhone
   log_start();
#endif                                  /* HostPhone */
#ifdef __ANDROID__
   atexit(app_end);
   status = run_on_thread(argc, argv);
#else                                   /* __ANDROID__ */
   status = run_program(argc, argv);
#endif                                  /* __ANDROID__ */
   fflush(NULL);
#ifdef HostPhone
   /*
    * The run-time system holds one program for the life of the
    * process, and the system may start main() again in a process it
    * kept, so the process ends here.
    */
#ifdef __ANDROID__
   app_end();
#else                                   /* __ANDROID__ */
   log_end();
   if (status != 0)
      show_error();
#endif                                  /* __ANDROID__ */
   _exit(status);
#endif                                  /* HostPhone */
   return status;
}
