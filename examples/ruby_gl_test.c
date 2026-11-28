#include <EGL/egl.h>
#include <EGL/eglext.h>
#include <GLES3/gl3.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define WIDTH 64
#define HEIGHT 64

static void
egl_error(const char *what)
{
   fprintf(stderr, "FAIL %s: EGL error 0x%x\n", what, eglGetError());
}

static GLuint
compile_shader(GLenum type, const char *source)
{
   GLuint shader = glCreateShader(type);
   GLint ok = GL_FALSE;

   if (!shader)
      return 0;
   glShaderSource(shader, 1, &source, NULL);
   glCompileShader(shader);
   glGetShaderiv(shader, GL_COMPILE_STATUS, &ok);
   if (!ok) {
      char log[1024];
      glGetShaderInfoLog(shader, sizeof(log), NULL, log);
      fprintf(stderr, "FAIL shader compile: %s\n", log);
      glDeleteShader(shader);
      return 0;
   }
   return shader;
}

static GLuint
create_program(void)
{
   static const char vs[] =
      "#version 300 es\n"
      "void main() {\n"
      "  vec2 p = gl_VertexID == 0 ? vec2(-1.0, -1.0) :\n"
      "          gl_VertexID == 1 ? vec2(3.0, -1.0) : vec2(-1.0, 3.0);\n"
      "  gl_Position = vec4(p, 0.0, 1.0);\n"
      "}\n";
   static const char fs[] =
      "#version 300 es\n"
      "precision highp float;\n"
      "out vec4 color;\n"
      "void main() { color = vec4(0.0, 1.0, 0.0, 1.0); }\n";
   GLuint vert = compile_shader(GL_VERTEX_SHADER, vs);
   GLuint frag = compile_shader(GL_FRAGMENT_SHADER, fs);
   GLuint program = 0;
   GLint ok = GL_FALSE;

   if (!vert || !frag)
      goto out;
   program = glCreateProgram();
   glAttachShader(program, vert);
   glAttachShader(program, frag);
   glLinkProgram(program);
   glGetProgramiv(program, GL_LINK_STATUS, &ok);
   if (!ok) {
      char log[1024];
      glGetProgramInfoLog(program, sizeof(log), NULL, log);
      fprintf(stderr, "FAIL program link: %s\n", log);
      glDeleteProgram(program);
      program = 0;
   }
out:
   if (vert)
      glDeleteShader(vert);
   if (frag)
      glDeleteShader(frag);
   return program;
}

int
main(void)
{
   EGLDisplay display = EGL_NO_DISPLAY;
   EGLConfig config = NULL;
   EGLContext context = EGL_NO_CONTEXT;
   EGLSurface surface = EGL_NO_SURFACE;
   GLuint texture = 0, fbo = 0, vao = 0, program = 0;
   EGLint count = 0;
   unsigned char pixel[4] = {0};
   const char *renderer;
   int ret = 1;

   setenv("MESA_LOADER_DRIVER_OVERRIDE", "panfrost", 1);
   display = eglGetPlatformDisplay(EGL_PLATFORM_SURFACELESS_MESA,
                                   (void *)0, NULL);
   if (display == EGL_NO_DISPLAY) {
      egl_error("eglGetPlatformDisplay");
      return 1;
   }
   if (!eglInitialize(display, NULL, NULL)) {
      egl_error("eglInitialize");
      goto out;
   }
   printf("EGL initialized: version=%s vendor=%s\n",
          eglQueryString(display, EGL_VERSION),
          eglQueryString(display, EGL_VENDOR));

   {
      const EGLint attrs[] = {
         EGL_SURFACE_TYPE, EGL_PBUFFER_BIT,
         EGL_RENDERABLE_TYPE, EGL_OPENGL_ES3_BIT_KHR,
         EGL_RED_SIZE, 8,
         EGL_GREEN_SIZE, 8,
         EGL_BLUE_SIZE, 8,
         EGL_ALPHA_SIZE, 8,
         EGL_NONE,
      };
      if (!eglChooseConfig(display, attrs, &config, 1, &count) || count != 1) {
         egl_error("eglChooseConfig");
         goto out;
      }
   }

   {
      const EGLint surface_attrs[] = {
         EGL_WIDTH, WIDTH,
         EGL_HEIGHT, HEIGHT,
         EGL_NONE,
      };
      surface = eglCreatePbufferSurface(display, config, surface_attrs);
      if (surface == EGL_NO_SURFACE) {
         egl_error("eglCreatePbufferSurface");
         goto out;
      }
   }

   {
      const EGLint context_attrs[] = {
         EGL_CONTEXT_CLIENT_VERSION, 3,
         EGL_NONE,
      };
      context = eglCreateContext(display, config, EGL_NO_CONTEXT, context_attrs);
      if (context == EGL_NO_CONTEXT) {
         egl_error("eglCreateContext");
         goto out;
      }
   }
   if (!eglMakeCurrent(display, surface, surface, context)) {
      egl_error("eglMakeCurrent");
      goto out;
   }

   renderer = (const char *)glGetString(GL_RENDERER);
   printf("GL renderer=%s version=%s\n", renderer ? renderer : "unknown",
          glGetString(GL_VERSION));

   program = create_program();
   if (!program)
      goto out;
   glGenVertexArrays(1, &vao);
   glBindVertexArray(vao);
   glUseProgram(program);
   glGenTextures(1, &texture);
   glBindTexture(GL_TEXTURE_2D, texture);
   glTexStorage2D(GL_TEXTURE_2D, 1, GL_RGBA8, WIDTH, HEIGHT);
   glGenFramebuffers(1, &fbo);
   glBindFramebuffer(GL_FRAMEBUFFER, fbo);
   glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D,
                          texture, 0);
   if (glCheckFramebufferStatus(GL_FRAMEBUFFER) != GL_FRAMEBUFFER_COMPLETE) {
      fprintf(stderr, "FAIL framebuffer incomplete: 0x%x\n",
              glCheckFramebufferStatus(GL_FRAMEBUFFER));
      goto out;
   }

   glViewport(0, 0, WIDTH, HEIGHT);
   glDisable(GL_DEPTH_TEST);
   glDisable(GL_BLEND);
   glDisable(GL_CULL_FACE);
   glClearColor(0.0f, 0.0f, 0.0f, 1.0f);
   glClear(GL_COLOR_BUFFER_BIT);
   glDrawArrays(GL_TRIANGLES, 0, 3);
   glFinish();
   glReadPixels(WIDTH / 2, HEIGHT / 2, 1, 1, GL_RGBA, GL_UNSIGNED_BYTE, pixel);
   printf("pixel=(%u,%u,%u,%u) expected=(0,255,0,255)\n",
          pixel[0], pixel[1], pixel[2], pixel[3]);

   if (pixel[0] == 0 && pixel[1] == 255 && pixel[2] == 0 && pixel[3] == 255) {
      puts("PASS offscreen triangle");
      ret = 0;
   } else {
      puts("FAIL offscreen triangle pixel mismatch");
   }

out:
   if (fbo)
      glDeleteFramebuffers(1, &fbo);
   if (texture)
      glDeleteTextures(1, &texture);
   if (vao)
      glDeleteVertexArrays(1, &vao);
   if (program)
      glDeleteProgram(program);
   if (context != EGL_NO_CONTEXT)
      eglDestroyContext(display, context);
   if (surface != EGL_NO_SURFACE)
      eglDestroySurface(display, surface);
   if (display != EGL_NO_DISPLAY)
      eglTerminate(display);
   return ret;
}
