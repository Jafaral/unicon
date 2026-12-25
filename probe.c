#include <stdio.h>
#include <SDL3/SDL.h>
#include <windows.h>
#include <GL/gl.h>
int main(int argc, char **argv){
  int es = argc > 1 && argv[1][0]=='1', hint = argc > 2 && argv[2][0]=='1', depth = argc > 3 && argv[3][0]=='1';
  setvbuf(stdout,0,_IONBF,0);
  if (hint) { SDL_SetHint(SDL_HINT_OPENGL_ES_DRIVER,"1"); }
  SDL_SetLogPriorities(SDL_LOG_PRIORITY_VERBOSE);
  if(!SDL_Init(SDL_INIT_VIDEO)) return puts(SDL_GetError()),1;
  SDL_GL_ResetAttributes();
  if (!depth) SDL_GL_SetAttribute(SDL_GL_FRAMEBUFFER_SRGB_CAPABLE,0);
  SDL_GL_SetAttribute(SDL_GL_CONTEXT_PROFILE_MASK, es?SDL_GL_CONTEXT_PROFILE_ES:SDL_GL_CONTEXT_PROFILE_CORE);
  SDL_GL_SetAttribute(SDL_GL_CONTEXT_MAJOR_VERSION,3); SDL_GL_SetAttribute(SDL_GL_CONTEXT_MINOR_VERSION,es?0:3);
  SDL_Window *w=SDL_CreateWindow("p",64,64,SDL_WINDOW_OPENGL|SDL_WINDOW_HIDDEN);
  printf("es %d hint %d: window %p %s\n",es,hint,(void*)w,w?"":SDL_GetError()); if(!w) return 1;
  SDL_GLContext c=SDL_GL_CreateContext(w);
  printf("context %p %s\n",(void*)c,c?"":SDL_GetError()); if(!c) return 1;
  const char *(APIENTRY *gs)(unsigned)=(void*)SDL_GL_GetProcAddress("glGetString");
  printf("opengl32: %s\nSDL's: %s\nwgl ctx %p\n", glGetString(GL_VERSION)?(char*)glGetString(GL_VERSION):"NULL", gs?gs(0x1F02):"none",(void*)wglGetCurrentContext());
  const char *(WINAPI *we)(HDC)=(void*)wglGetProcAddress("wglGetExtensionsStringARB");
  if(we) printf("%s\n", we(wglGetCurrentDC()));
  return 0; }
