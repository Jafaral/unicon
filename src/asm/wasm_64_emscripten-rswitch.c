/*
 * Context switch for WebAssembly, compiled by Emscripten.
 *
 * A WebAssembly program cannot load a stack pointer that changes the
 * stack its calls and local variables are on.  Its engine switches
 * stacks instead: with JavaScript Promise Integration (JSPI, emcc
 * -sJSPI) a call that enters WebAssembly through a "promising" export
 * runs on a stack of its own, and a call to a "suspending" import that
 * returns a promise leaves that stack as it is until the promise is
 * resolved.  Each co-expression is entered through such an export, and
 * coswitch() is such an import: the promise of the co-expression that
 * is left is resolved when another one switches back to it.
 *
 * What C keeps in memory, the variables whose address is taken, is on
 * a second stack in the program's memory, which Emscripten's stack
 * pointer is for.  It is the co-expression's own C stack, as on other
 * systems.
 *
 *     cstate[0]   Emscripten's stack pointer
 *
 * No JavaScript frame may be between the export and coswitch(), so
 * setjmp() and longjmp() have to be WebAssembly's own (emcc
 * -sSUPPORT_LONGJMP=wasm).
 */

#include <emscripten.h>
#include <emscripten/stack.h>

typedef long word;

extern void _emscripten_stack_restore(void *sp);

extern void new_context(int fsig, void *cargp);
extern void syserr(char *s);

/*
 * Leave the running co-expression in the promise that this returns, and
 * enter the one whose state is at ncs.  The new one starts, or goes on,
 * once this one is suspended.  The "__asyncjs__" in the name is what
 * makes a function a suspending import.
 *
 * An exception that leaves a co-expression ends the program: exit(), stop()
 * and a run-time error, whose longjmp() is one, or a trap.  It goes on in
 * &main, the first to be left, where the program was entered.
 */
EM_JS(void, __asyncjs__unicon_coswitch, (word *ocs, word *ncs, int first), {
   const waiting = (Module["unicon_waiting"] ||= new Map());
   const top = (Module["unicon_main"] ||= ocs);
   return new Promise((resolve, reject) => {
      waiting.set(ocs, { resolve, reject });
      if (first) {
         const next = waiting.get(ncs);
         waiting.delete(ncs);
         next.resolve();
         }
      else {
         const start = (Module["unicon_costart"] ||=
            WebAssembly.promising(wasmExports["unicon_costart"]));
         Promise.resolve().then(() => start(ncs)).catch((e) => {
            if (e !== waiting)          /* not one that was freed */
               waiting.get(top).reject(e);
            });
         }
      });
   });

/*
 * coclean() calls this for a co-expression that is about to be freed.  The
 * engine keeps a stack until its function ends, so end it, with an
 * exception that no C code sees.
 */
EM_JS(void, unicon_coforget, (word *cs), {
   const waiting = Module["unicon_waiting"];
   waiting?.get(cs)?.reject(waiting);
   waiting?.delete(cs);
   });

/*
 * The first activation of a co-expression.
 */
EMSCRIPTEN_KEEPALIVE void unicon_costart(word *ncs)
{
   _emscripten_stack_restore((void *)ncs[0]);
   new_context(0, 0);
   syserr("new_context() returned in coswitch");
}

int coswitch(word *ocs, word *ncs, int first)
{
   ocs[0] = (word)emscripten_stack_get_current();
   __asyncjs__unicon_coswitch(ocs, ncs, first);
   _emscripten_stack_restore((void *)ocs[0]);
   return 0;
}
