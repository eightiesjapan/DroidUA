#ifdef __ANDROID__
#define GL_GLEXT_PROTOTYPES 1
#include "android_crt.h"
#include "android_display.h"
#include "system.h"
#include <GL/gl.h>
#include <GL/glext.h>
#include <algorithm>
#include <string>

namespace AndroidCrt {
namespace {
// Curve, mask and corner values follow fakelottes-geom-mini's defaults; the
// brightness lift (1.25 in linear light) keeps the picture close to the
// original while the mask still reads clearly.
const char *kVertex =
    "varying vec2 vUV;\n"
    "void main()\n"
    "{\n"
    "    gl_Position = gl_Vertex;\n"
    "    vUV = gl_MultiTexCoord0.xy;\n"
    "}\n";

const char *kFragment =
    "uniform sampler2D picture;\n"
    "uniform vec4 tube;\n" // origin and size of the tube inside the buffer (0..1)
    "varying vec2 vUV;\n"
    "vec2 warp(vec2 p)\n"
    "{\n"
    "    p = p * 2.0 - 1.0;\n"
    "    p *= vec2(1.0 + p.y * p.y * 0.031, 1.0 + p.x * p.x * 0.041);\n"
    "    return p * 0.5 + 0.5;\n"
    "}\n"
    "void main()\n"
    "{\n"
    "    vec2 pos = warp(vUV);\n"
    "    if (pos.x <= 0.0001 || pos.x >= 0.9999 || pos.y <= 0.0001 || pos.y >= 0.9999)\n"
    "    {\n"
    "        gl_FragColor = vec4(0.0, 0.0, 0.0, 1.0);\n"
    "        return;\n"
    "    }\n"
    "    vec3 c = pow(texture2D(picture, tube.xy + pos * tube.zw).rgb, vec3(2.5));\n"
    // Compressed TV shadow mask, in screen pixels.
    "    vec2 f = gl_FragCoord.xy * 1.0001;\n"
    "    float odd = fract(f.x * 0.166666666) < 0.5 ? 1.0 : 0.0;\n"
    "    float line = fract((f.y + odd) * 0.5) < 0.5 ? 0.5 : 1.5;\n"
    "    float ph = fract(f.x * 0.333333333);\n"
    "    vec3 mask = vec3(0.5);\n"
    "    if (ph < 0.333) mask.r = 1.5; else if (ph < 0.666) mask.g = 1.5; else mask.b = 1.5;\n"
    "    c *= mask * line;\n"
    // Rounded corners with a soft edge.
    "    vec2 cc = min(pos, vec2(1.0) - pos);\n"
    "    vec2 cd = vec2(0.02) - min(cc, vec2(0.02));\n"
    "    c *= clamp((0.02 - length(cd)) * 600.0, 0.0, 1.0) * 1.25;\n"
    "    gl_FragColor = vec4(pow(c, vec3(1.0 / 2.2)), 1.0);\n"
    "}\n";

GLuint fbo = 0, colorTex = 0, depthRb = 0, program = 0;
GLint locPicture = -1, locTube = -1;
int bufW = 0, bufH = 0;
bool failed = false, active = false;

GLuint Compile(GLenum type, const char *src)
{
    GLuint sh = glCreateShader(type);
    glShaderSource(sh, 1, &src, nullptr);
    glCompileShader(sh);
    GLint ok = 0;
    glGetShaderiv(sh, GL_COMPILE_STATUS, &ok);
    if (!ok) {
        char log[1024] = {};
        glGetShaderInfoLog(sh, sizeof(log) - 1, nullptr, log);
        SDL_LogError(SDL_LOG_CATEGORY_APPLICATION, "DroidUA CRT shader: %s", log);
        glDeleteShader(sh);
        return 0;
    }
    return sh;
}

bool EnsureProgram()
{
    if (program) return true;
    GLuint vs = Compile(GL_VERTEX_SHADER, kVertex), fs = Compile(GL_FRAGMENT_SHADER, kFragment);
    if (!vs || !fs) return false;
    program = glCreateProgram();
    glAttachShader(program, vs);
    glAttachShader(program, fs);
    glLinkProgram(program);
    glDeleteShader(vs);
    glDeleteShader(fs);
    GLint ok = 0;
    glGetProgramiv(program, GL_LINK_STATUS, &ok);
    if (!ok) {
        char log[1024] = {};
        glGetProgramInfoLog(program, sizeof(log) - 1, nullptr, log);
        SDL_LogError(SDL_LOG_CATEGORY_APPLICATION, "DroidUA CRT program: %s", log);
        glDeleteProgram(program);
        program = 0;
        return false;
    }
    locPicture = glGetUniformLocation(program, "picture");
    locTube = glGetUniformLocation(program, "tube");
    return true;
}

void FreeBuffer()
{
    if (fbo) glDeleteFramebuffers(1, &fbo);
    if (colorTex) glDeleteTextures(1, &colorTex);
    if (depthRb) glDeleteRenderbuffers(1, &depthRb);
    fbo = colorTex = depthRb = 0;
    bufW = bufH = 0;
}

bool EnsureBuffer(int w, int h)
{
    if (fbo && w == bufW && h == bufH) return true;
    FreeBuffer();
    glGenTextures(1, &colorTex);
    glBindTexture(GL_TEXTURE_2D, colorTex);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
    glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA, w, h, 0, GL_RGBA, GL_UNSIGNED_BYTE, nullptr);
    glBindTexture(GL_TEXTURE_2D, 0);
    glGenRenderbuffers(1, &depthRb);
    glBindRenderbuffer(GL_RENDERBUFFER, depthRb);
    glRenderbufferStorage(GL_RENDERBUFFER, GL_DEPTH_COMPONENT24, w, h);
    glBindRenderbuffer(GL_RENDERBUFFER, 0);
    glGenFramebuffers(1, &fbo);
    glBindFramebuffer(GL_FRAMEBUFFER, fbo);
    glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, colorTex, 0);
    glFramebufferRenderbuffer(GL_FRAMEBUFFER, GL_DEPTH_ATTACHMENT, GL_RENDERBUFFER, depthRb);
    const GLenum status = glCheckFramebufferStatus(GL_FRAMEBUFFER);
    glBindFramebuffer(GL_FRAMEBUFFER, 0);
    if (status != GL_FRAMEBUFFER_COMPLETE) {
        SDL_LogError(SDL_LOG_CATEGORY_APPLICATION, "DroidUA CRT buffer incomplete (0x%x)", status);
        FreeBuffer();
        return false;
    }
    bufW = w; bufH = h;
    SDL_Log("DroidUA CRT filter buffer: %dx%d", w, h);
    return true;
}

inline void Warp(float &u, float &v)
{
    float x = u * 2.0f - 1.0f, y = v * 2.0f - 1.0f;
    const float nx = x * (1.0f + y * y * 0.031f), ny = y * (1.0f + x * x * 0.041f);
    u = nx * 0.5f + 0.5f; v = ny * 0.5f + 0.5f;
}

bool Enabled() { return Android::CrtFilter() && !failed; }
}

SDL_Rect Tube()
{
    const SDL_Rect vp = Android::Viewport();
    if (Android::InMission()) return vp;
    // Menus: the 4:3 picture plus the generated side panels form one screen.
    const Common::Point win = System::GetResolution();
    return SDL_Rect{0, vp.y, win.x, vp.h};
}

bool BeginFrame(int windowW, int windowH)
{
    active = false;
    if (!Enabled() || windowW <= 0 || windowH <= 0) {
        if (fbo && !Android::CrtFilter()) FreeBuffer(); // give the memory back when switched off
        return false;
    }
    if (!EnsureProgram() || !EnsureBuffer(windowW, windowH)) {
        failed = true; // stay off for this session; the game keeps working without it
        SDL_LogError(SDL_LOG_CATEGORY_APPLICATION, "DroidUA CRT filter unavailable on this device");
        return false;
    }
    glBindFramebuffer(GL_FRAMEBUFFER, fbo);
    active = true;
    return true;
}

bool Active() { return active; }

void Present()
{
    if (!active) return;
    active = false;
    const Common::Point win = System::GetResolution();
    glBindFramebuffer(GL_FRAMEBUFFER, 0);

    const GLboolean scissor = glIsEnabled(GL_SCISSOR_TEST);
    const GLboolean colorArray = glIsEnabled(GL_COLOR_ARRAY);
    const GLboolean texArray = glIsEnabled(GL_TEXTURE_COORD_ARRAY);
    glDisable(GL_SCISSOR_TEST);
    glDisable(GL_BLEND);
    glDisable(GL_DEPTH_TEST);
    glDisable(GL_ALPHA_TEST);
    glDepthMask(GL_TRUE);
    glViewport(0, 0, win.x, win.y);
    glClearColor(0, 0, 0, 1);
    glClear(GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT);

    const SDL_Rect t = Tube();
    const int glY = win.y - t.y - t.h;
    glViewport(t.x, glY, t.w, t.h);
    glUseProgram(program);
    glActiveTexture(GL_TEXTURE0);
    glBindTexture(GL_TEXTURE_2D, colorTex);
    glUniform1i(locPicture, 0);
    glUniform4f(locTube, float(t.x) / bufW, float(glY) / bufH, float(t.w) / bufW, float(t.h) / bufH);

    static const GLfloat pos[8] = {-1, -1, 1, -1, 1, 1, -1, 1};
    static const GLfloat uv[8] = {0, 0, 1, 0, 1, 1, 0, 1};
    glDisableClientState(GL_COLOR_ARRAY);
    glEnableClientState(GL_VERTEX_ARRAY);
    glEnableClientState(GL_TEXTURE_COORD_ARRAY);
    glClientActiveTexture(GL_TEXTURE0);
    glVertexPointer(2, GL_FLOAT, 0, pos);
    glTexCoordPointer(2, GL_FLOAT, 0, uv);
    glDrawArrays(GL_TRIANGLE_FAN, 0, 4);

    glUseProgram(0);
    if (!texArray) glDisableClientState(GL_TEXTURE_COORD_ARRAY);
    if (colorArray) glEnableClientState(GL_COLOR_ARRAY);
    if (scissor) glEnable(GL_SCISSOR_TEST);
}

void ScreenToContent(float &x, float &y)
{
    if (!Enabled()) return;
    const SDL_Rect t = Tube();
    if (t.w <= 0 || t.h <= 0) return;
    float u = (x - t.x) / t.w, v = (y - t.y) / t.h;
    if (u < 0 || u > 1 || v < 0 || v > 1) return;
    Warp(u, v);
    x = t.x + std::max(0.0f, std::min(1.0f, u)) * t.w;
    y = t.y + std::max(0.0f, std::min(1.0f, v)) * t.h;
}

void ContentToScreen(float &x, float &y)
{
    if (!Enabled()) return;
    const SDL_Rect t = Tube();
    if (t.w <= 0 || t.h <= 0) return;
    const float cu = (x - t.x) / t.w, cv = (y - t.y) / t.h;
    float u = cu, v = cv;
    for (int i = 0; i < 6; ++i) { // the curve is close to identity: a few fixed-point steps
        float wu = u, wv = v;
        Warp(wu, wv);
        u += cu - wu; v += cv - wv;
    }
    x = t.x + u * t.w;
    y = t.y + v * t.h;
}
}
#endif
