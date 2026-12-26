#include "gl_renderer.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <numbers>
#include <optional>
#include <span>
#include <stdexcept>
#include <string>

#include "gl_shaders.hpp"

namespace bg::sdl {

namespace {

// ---- The slice of OpenGL 3.3 core this renderer uses, loaded at runtime --------------------
#ifdef _WIN32
#define BG_GLAPI __stdcall
#else
#define BG_GLAPI
#endif

using GLenum = unsigned int;
using GLuint = unsigned int;
using GLint = int;
using GLsizei = int;
using GLfloat = float;
using GLchar = char;
using GLboolean = unsigned char;
using GLbitfield = unsigned int;
using GLsizeiptr = std::ptrdiff_t;

constexpr GLenum GL_COLOR_BUFFER_BIT = 0x4000, GL_DEPTH_BUFFER_BIT = 0x0100, GL_NONE = 0;
constexpr GLenum GL_DEPTH_TEST = 0x0B71, GL_BLEND = 0x0BE2, GL_CULL_FACE = 0x0B44, GL_MULTISAMPLE = 0x809D, GL_POLYGON_OFFSET_FILL = 0x8037;
constexpr GLenum GL_SRC_ALPHA = 0x0302, GL_ONE_MINUS_SRC_ALPHA = 0x0303, GL_ONE = 1, GL_LEQUAL = 0x0203, GL_GREATER = 0x0204, GL_BACK = 0x0405, GL_CCW = 0x0901;
constexpr GLenum GL_TRIANGLES = 0x0004, GL_UNSIGNED_INT = 0x1405, GL_FLOAT = 0x1406, GL_UNSIGNED_BYTE = 0x1401;
constexpr GLenum GL_ARRAY_BUFFER = 0x8892, GL_ELEMENT_ARRAY_BUFFER = 0x8893, GL_STATIC_DRAW = 0x88E4, GL_STREAM_DRAW = 0x88E0;
constexpr GLenum GL_VERTEX_SHADER = 0x8B31, GL_FRAGMENT_SHADER = 0x8B30, GL_COMPILE_STATUS = 0x8B81, GL_LINK_STATUS = 0x8B82;
constexpr GLenum GL_BGRA = 0x80E1, GL_PACK_ALIGNMENT = 0x0D05;
constexpr GLenum GL_FRAMEBUFFER = 0x8D40, GL_READ_FRAMEBUFFER = 0x8CA8, GL_DRAW_FRAMEBUFFER = 0x8CA9, GL_RENDERBUFFER = 0x8D41;
constexpr GLenum GL_COLOR_ATTACHMENT0 = 0x8CE0, GL_DEPTH_ATTACHMENT = 0x8D00, GL_FRAMEBUFFER_COMPLETE = 0x8CD5;
constexpr GLenum GL_RGBA8 = 0x8058, GL_RGBA16F = 0x881A, GL_DEPTH_COMPONENT24 = 0x81A6, GL_DEPTH_COMPONENT = 0x1902, GL_MAX_SAMPLES = 0x8D57;
constexpr GLenum GL_NEAREST = 0x2600, GL_LINEAR = 0x2601, GL_LINEAR_MIPMAP_LINEAR = 0x2703, GL_REPEAT = 0x2901;
constexpr GLenum GL_TEXTURE_2D = 0x0DE1, GL_TEXTURE0 = 0x84C0, GL_RGBA = 0x1908, GL_UNPACK_ALIGNMENT = 0x0CF5;
constexpr GLenum GL_TEXTURE_CUBE_MAP = 0x8513, GL_TEXTURE_CUBE_MAP_POSITIVE_X = 0x8515, GL_TEXTURE_CUBE_MAP_SEAMLESS = 0x884F;
constexpr GLenum GL_TEXTURE_COMPARE_MODE = 0x884C, GL_TEXTURE_COMPARE_FUNC = 0x884D, GL_COMPARE_REF_TO_TEXTURE = 0x884E;
constexpr GLenum GL_TEXTURE_MIN_FILTER = 0x2801, GL_TEXTURE_MAG_FILTER = 0x2800, GL_TEXTURE_WRAP_S = 0x2802, GL_TEXTURE_WRAP_T = 0x2803, GL_TEXTURE_WRAP_R = 0x8072;
constexpr GLenum GL_CLAMP_TO_EDGE = 0x812F;
constexpr GLboolean GL_FALSE = 0, GL_TRUE = 1;

#define BG_GL_FUNCTIONS(X)                                                                          \
    X(void, Viewport, GLint, GLint, GLsizei, GLsizei)                                               \
    X(void, ClearColor, GLfloat, GLfloat, GLfloat, GLfloat)                                         \
    X(void, Clear, GLbitfield)                                                                      \
    X(void, Enable, GLenum)                                                                         \
    X(void, Disable, GLenum)                                                                        \
    X(void, BlendFunc, GLenum, GLenum)                                                              \
    X(void, DepthFunc, GLenum)                                                                      \
    X(void, DepthMask, GLboolean)                                                                   \
    X(void, CullFace, GLenum)                                                                       \
    X(void, FrontFace, GLenum)                                                                      \
    X(void, PolygonOffset, GLfloat, GLfloat)                                                        \
    X(void, PixelStorei, GLenum, GLint)                                                             \
    X(void, ReadBuffer, GLenum)                                                                     \
    X(void, DrawBuffer, GLenum)                                                                     \
    X(void, ReadPixels, GLint, GLint, GLsizei, GLsizei, GLenum, GLenum, void*)                      \
    X(GLuint, CreateShader, GLenum)                                                                 \
    X(void, ShaderSource, GLuint, GLsizei, const GLchar* const*, const GLint*)                      \
    X(void, CompileShader, GLuint)                                                                  \
    X(void, GetShaderiv, GLuint, GLenum, GLint*)                                                    \
    X(void, GetShaderInfoLog, GLuint, GLsizei, GLsizei*, GLchar*)                                   \
    X(void, DeleteShader, GLuint)                                                                   \
    X(GLuint, CreateProgram)                                                                        \
    X(void, AttachShader, GLuint, GLuint)                                                           \
    X(void, LinkProgram, GLuint)                                                                    \
    X(void, GetProgramiv, GLuint, GLenum, GLint*)                                                   \
    X(void, GetProgramInfoLog, GLuint, GLsizei, GLsizei*, GLchar*)                                  \
    X(void, UseProgram, GLuint)                                                                     \
    X(void, DeleteProgram, GLuint)                                                                  \
    X(GLint, GetUniformLocation, GLuint, const GLchar*)                                             \
    X(void, UniformMatrix4fv, GLint, GLsizei, GLboolean, const GLfloat*)                            \
    X(void, Uniform4f, GLint, GLfloat, GLfloat, GLfloat, GLfloat)                                   \
    X(void, Uniform3f, GLint, GLfloat, GLfloat, GLfloat)                                            \
    X(void, Uniform2f, GLint, GLfloat, GLfloat)                                                     \
    X(void, Uniform1f, GLint, GLfloat)                                                              \
    X(void, Uniform1i, GLint, GLint)                                                                \
    X(void, Uniform4fv, GLint, GLsizei, const GLfloat*)                                             \
    X(void, Uniform1fv, GLint, GLsizei, const GLfloat*)                                             \
    X(void, GenVertexArrays, GLsizei, GLuint*)                                                      \
    X(void, BindVertexArray, GLuint)                                                                \
    X(void, DeleteVertexArrays, GLsizei, const GLuint*)                                             \
    X(void, GenBuffers, GLsizei, GLuint*)                                                           \
    X(void, BindBuffer, GLenum, GLuint)                                                             \
    X(void, BufferData, GLenum, GLsizeiptr, const void*, GLenum)                                    \
    X(void, DeleteBuffers, GLsizei, const GLuint*)                                                  \
    X(void, EnableVertexAttribArray, GLuint)                                                        \
    X(void, VertexAttribPointer, GLuint, GLint, GLenum, GLboolean, GLsizei, const void*)            \
    X(void, DrawElements, GLenum, GLsizei, GLenum, const void*)                                     \
    X(void, DrawArrays, GLenum, GLint, GLsizei)                                                     \
    X(void, GetIntegerv, GLenum, GLint*)                                                            \
    X(void, GenFramebuffers, GLsizei, GLuint*)                                                      \
    X(void, DeleteFramebuffers, GLsizei, const GLuint*)                                             \
    X(void, BindFramebuffer, GLenum, GLuint)                                                        \
    X(GLenum, CheckFramebufferStatus, GLenum)                                                       \
    X(void, FramebufferRenderbuffer, GLenum, GLenum, GLenum, GLuint)                                \
    X(void, FramebufferTexture2D, GLenum, GLenum, GLenum, GLuint, GLint)                            \
    X(void, GenRenderbuffers, GLsizei, GLuint*)                                                     \
    X(void, DeleteRenderbuffers, GLsizei, const GLuint*)                                            \
    X(void, BindRenderbuffer, GLenum, GLuint)                                                       \
    X(void, RenderbufferStorageMultisample, GLenum, GLsizei, GLenum, GLsizei, GLsizei)              \
    X(void, BlitFramebuffer, GLint, GLint, GLint, GLint, GLint, GLint, GLint, GLint, GLbitfield, GLenum) \
    X(void, GenTextures, GLsizei, GLuint*)                                                          \
    X(void, DeleteTextures, GLsizei, const GLuint*)                                                 \
    X(void, BindTexture, GLenum, GLuint)                                                            \
    X(void, ActiveTexture, GLenum)                                                                  \
    X(void, TexParameteri, GLenum, GLenum, GLint)                                                   \
    X(void, GenerateMipmap, GLenum)                                                                 \
    X(void, TexImage2D, GLenum, GLint, GLint, GLsizei, GLsizei, GLint, GLenum, GLenum, const void*)

struct Gl {
#define BG_GL_MEMBER(ret, name, ...) ret(BG_GLAPI* name)(__VA_ARGS__) = nullptr;
    BG_GL_FUNCTIONS(BG_GL_MEMBER)
#undef BG_GL_MEMBER

    explicit Gl(GlRenderer::Loader load) {
#define BG_GL_LOAD(ret, name, ...)                                                                  \
    name = reinterpret_cast<ret(BG_GLAPI*)(__VA_ARGS__)>(load("gl" #name));                         \
    if (name == nullptr) throw std::runtime_error("OpenGL 3.3 function gl" #name " is unavailable");
        BG_GL_FUNCTIONS(BG_GL_LOAD)
#undef BG_GL_LOAD
    }
};

struct OverlayVertexData {
    float x, y, r, g, b, a;
    float u = 0.5f, v = 0.5f;
};

struct GpuMesh {
    bool skinned = false;
    GLuint vao = 0;
    GLuint vbo = 0;
    GLuint ebo = 0;
    GLsizei indexCount = 0;
    float radius = 0; // of the bounding sphere around the model origin
};

/// A mesh draw, kept until finishFrame: the shadow maps need every caster before shading starts.
struct Draw {
    MeshId mesh = 0;
    gfx::Mat4 model;
    Color color;
    float emissive = 0;
    bool silhouette = false;
    uint32_t jointFirst = 0, jointCount = 0;
    gfx::Surface surface;
};

float channel(uint8_t c) { return static_cast<float>(c) / 255.0f; }

constexpr int SunShadowSize = 2048;
constexpr float SunShadowExtent = 3200; // half the side of the square it covers, world units
constexpr int CubeShadowSize = 512;
constexpr int BloomLevels = 7; // 1/2 .. 1/128 of the screen
// UE's six bloom tints (0.3465, 0.138, 0.1176, 0.066, 0.066, 0.061) spread over the levels whose
// blur is about as wide as its sizes (0.3% to 64% of the screen width, times its size scale of 4).
constexpr std::array<float, BloomLevels> BloomWeights{0, 0, 0.17f, 0.17f, 0.14f, 0.12f, 0.19f};

// Cube faces in OpenGL's order (+x, -x, +y, -y, +z, -z), with the up vectors its layout expects.
constexpr std::array<gfx::Vec3f, 6> CubeForward{{{1, 0, 0}, {-1, 0, 0}, {0, 1, 0}, {0, -1, 0}, {0, 0, 1}, {0, 0, -1}}};
constexpr std::array<gfx::Vec3f, 6> CubeUp{{{0, -1, 0}, {0, -1, 0}, {0, 0, 1}, {0, 0, -1}, {0, -1, 0}, {0, -1, 0}}};

} // namespace

struct GlRenderer::Impl {
    Gl gl;
    /// The uniforms both mesh programs share (static and skinned).
    struct MeshProgram {
        GLuint id = 0;
        GLint viewProjection = -1, model = -1, color = -1, emissive = -1, lightDirection = -1, joints = -1, lit = -1, eye = -1;
        GLint roughness = -1, specular = -1, metallic = -1, ambient = -1, sunDirection = -1, sunColor = -1, sunShadowOn = -1, sunMatrix = -1, sunTexel = -1;
        GLint fogColor = -1, fogDensity = -1, fogFalloff = -1, pointCount = -1, pointPositionRadius = -1, pointColorSlot = -1, cubeTexel = -1, emit = -1;
        GLint snap = -1, textureSize = -1, textured = -1, affine = -1;
    };
    struct ShadowProgram {
        GLuint id = 0;
        GLint viewProjection = -1, model = -1, joints = -1, lightPosition = -1, lightRadius = -1;
    };
    MeshProgram meshProgram, skinnedProgram;
    /// [skinned][cube]
    ShadowProgram shadowPrograms[2][2];
    GLuint currentProgram = 0;
    GLuint overlayProgram = 0;
    GLint uViewport = -1;
    GLuint overlayVao = 0, overlayVbo = 0, screenVao = 0;
    GLint uTexture = -1;
    struct BloomDown {
        GLuint id = 0;
        GLint source = -1, texel = -1, first = -1;
    } bloomDown;
    struct BloomUp {
        GLuint id = 0;
        GLint source = -1, texel = -1, scale = -1, keep = -1;
    } bloomUp;
    struct Composite {
        GLuint id = 0;
        GLint scene = -1, bloom = -1, bloomTexel = -1, bloomIntensity = -1, exposure = -1, vignette = -1, viewport = -1, lit = -1;
    } composite;
    std::vector<GpuMesh> meshes;
    std::vector<OverlayVertexData> overlay;
    /// Overlay draws in order, split where the texture changes. textures[0] is plain white
    /// (rectangles and circles).
    struct Batch {
        GLuint texture = 0;
        size_t first = 0;
    };
    std::vector<Batch> batches;
    std::vector<GLuint> textures;
    std::vector<GLuint> surfaceTextures; // Surface::texture - 1
    gfx::RasterStyle style;

    // This frame, recorded.
    std::vector<Draw> draws;
    std::vector<gfx::Mat4> joints;
    gfx::Surface surface;
    gfx::Lighting lighting;
    bool lit = false;
    Color clear;
    gfx::Vec3f eye{}, focus{};
    gfx::Mat4 viewProjection = gfx::Mat4::identity();
    int width = 1, height = 1;
    float emitExposure = -1;
    std::array<float, shaders::EmitSteps + 1> emit{};

    void useTexture(GLuint texture) {
        if (batches.empty() || batches.back().texture != texture) batches.push_back({texture, overlay.size()});
    }

    // The scene renders offscreen in HDR (multisampled), resolves into a texture that the bloom
    // and the composite read, and the composite and the overlay go to an 8-bit multisampled
    // target, resolved into a plain one that is copied to the window and read for screenshots.
    // The window's own pixels are undefined wherever it is covered, so they are never read back.
    struct Target {
        GLuint framebuffer = 0, color = 0, depth = 0, texture = 0;
        int width = 0, height = 0;
    };
    Target sceneMs, scene, ldrMs, resolved;
    std::vector<Target> bloom;
    int targetWidth = 0, targetHeight = 0;
    GLint samples = 0;
    GLuint shadowFramebuffer = 0, sunShadow = 0;
    std::array<GLuint, shaders::MaxShadowed> cubeShadows{};

    void destroy(Target& t) {
        if (t.framebuffer != 0) gl.DeleteFramebuffers(1, &t.framebuffer);
        if (t.color != 0) gl.DeleteRenderbuffers(1, &t.color);
        if (t.depth != 0) gl.DeleteRenderbuffers(1, &t.depth);
        if (t.texture != 0) gl.DeleteTextures(1, &t.texture);
        t = {};
    }

    void checkComplete() {
        if (gl.CheckFramebufferStatus(GL_FRAMEBUFFER) != GL_FRAMEBUFFER_COMPLETE) throw std::runtime_error("offscreen framebuffer incomplete");
    }

    Target createRenderbuffers(int w, int h, GLint sampleCount, GLenum format, bool withDepth) {
        Target t;
        t.width = w;
        t.height = h;
        gl.GenFramebuffers(1, &t.framebuffer);
        gl.BindFramebuffer(GL_FRAMEBUFFER, t.framebuffer);
        gl.GenRenderbuffers(1, &t.color);
        gl.BindRenderbuffer(GL_RENDERBUFFER, t.color);
        gl.RenderbufferStorageMultisample(GL_RENDERBUFFER, sampleCount, format, w, h);
        gl.FramebufferRenderbuffer(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_RENDERBUFFER, t.color);
        if (withDepth) {
            gl.GenRenderbuffers(1, &t.depth);
            gl.BindRenderbuffer(GL_RENDERBUFFER, t.depth);
            gl.RenderbufferStorageMultisample(GL_RENDERBUFFER, sampleCount, GL_DEPTH_COMPONENT24, w, h);
            gl.FramebufferRenderbuffer(GL_FRAMEBUFFER, GL_DEPTH_ATTACHMENT, GL_RENDERBUFFER, t.depth);
        }
        checkComplete();
        return t;
    }

    Target createTexture(int w, int h) {
        Target t;
        t.width = w;
        t.height = h;
        gl.GenTextures(1, &t.texture);
        gl.BindTexture(GL_TEXTURE_2D, t.texture);
        gl.TexImage2D(GL_TEXTURE_2D, 0, static_cast<GLint>(GL_RGBA16F), w, h, 0, GL_RGBA, GL_FLOAT, nullptr);
        gl.TexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, static_cast<GLint>(GL_LINEAR));
        gl.TexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, static_cast<GLint>(GL_LINEAR));
        gl.TexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, static_cast<GLint>(GL_CLAMP_TO_EDGE));
        gl.TexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, static_cast<GLint>(GL_CLAMP_TO_EDGE));
        gl.GenFramebuffers(1, &t.framebuffer);
        gl.BindFramebuffer(GL_FRAMEBUFFER, t.framebuffer);
        gl.FramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, t.texture, 0);
        checkComplete();
        gl.BindTexture(GL_TEXTURE_2D, 0);
        return t;
    }

    void ensureTargets(int w, int h) {
        if (w == targetWidth && h == targetHeight) return;
        for (Target* t : {&sceneMs, &scene, &ldrMs, &resolved}) destroy(*t);
        for (Target& t : bloom) destroy(t);
        bloom.clear();
        sceneMs = createRenderbuffers(w, h, samples, GL_RGBA16F, true);
        scene = createTexture(w, h);
        for (int level = 0; level < BloomLevels; level++) {
            const int bw = w >> (level + 1), bh = h >> (level + 1);
            if (bw < 2 || bh < 2) break;
            bloom.push_back(createTexture(bw, bh));
        }
        ldrMs = createRenderbuffers(w, h, samples, GL_RGBA8, false);
        resolved = createRenderbuffers(w, h, 0, GL_RGBA8, false);
        targetWidth = w;
        targetHeight = h;
        gl.BindFramebuffer(GL_FRAMEBUFFER, 0);
    }

    GLuint createShadowTexture(GLenum target, int size) {
        GLuint t = 0;
        gl.GenTextures(1, &t);
        gl.BindTexture(target, t);
        if (target == GL_TEXTURE_CUBE_MAP) {
            for (GLenum face = 0; face < 6; face++)
                gl.TexImage2D(GL_TEXTURE_CUBE_MAP_POSITIVE_X + face, 0, static_cast<GLint>(GL_DEPTH_COMPONENT24), size, size, 0, GL_DEPTH_COMPONENT, GL_FLOAT, nullptr);
            gl.TexParameteri(target, GL_TEXTURE_WRAP_R, static_cast<GLint>(GL_CLAMP_TO_EDGE));
        } else {
            gl.TexImage2D(target, 0, static_cast<GLint>(GL_DEPTH_COMPONENT24), size, size, 0, GL_DEPTH_COMPONENT, GL_FLOAT, nullptr);
        }
        gl.TexParameteri(target, GL_TEXTURE_MIN_FILTER, static_cast<GLint>(GL_LINEAR));
        gl.TexParameteri(target, GL_TEXTURE_MAG_FILTER, static_cast<GLint>(GL_LINEAR));
        gl.TexParameteri(target, GL_TEXTURE_WRAP_S, static_cast<GLint>(GL_CLAMP_TO_EDGE));
        gl.TexParameteri(target, GL_TEXTURE_WRAP_T, static_cast<GLint>(GL_CLAMP_TO_EDGE));
        gl.TexParameteri(target, GL_TEXTURE_COMPARE_MODE, static_cast<GLint>(GL_COMPARE_REF_TO_TEXTURE));
        gl.TexParameteri(target, GL_TEXTURE_COMPARE_FUNC, static_cast<GLint>(GL_LEQUAL));
        gl.BindTexture(target, 0);
        return t;
    }

    explicit Impl(Loader load) : gl(load) {}

    GLuint compile(GLenum type, const char* source) {
        const GLuint shader = gl.CreateShader(type);
        gl.ShaderSource(shader, 1, &source, nullptr);
        gl.CompileShader(shader);
        GLint ok = 0;
        gl.GetShaderiv(shader, GL_COMPILE_STATUS, &ok);
        if (ok == 0) {
            std::string log(2048, '\0');
            gl.GetShaderInfoLog(shader, static_cast<GLsizei>(log.size()), nullptr, log.data());
            throw std::runtime_error("shader compile failed: " + log);
        }
        return shader;
    }

    GLuint link(const char* vertex, const char* fragment) {
        const GLuint vs = compile(GL_VERTEX_SHADER, vertex), fs = compile(GL_FRAGMENT_SHADER, fragment);
        const GLuint program = gl.CreateProgram();
        gl.AttachShader(program, vs);
        gl.AttachShader(program, fs);
        gl.LinkProgram(program);
        gl.DeleteShader(vs);
        gl.DeleteShader(fs);
        GLint ok = 0;
        gl.GetProgramiv(program, GL_LINK_STATUS, &ok);
        if (ok == 0) {
            std::string log(2048, '\0');
            gl.GetProgramInfoLog(program, static_cast<GLsizei>(log.size()), nullptr, log.data());
            throw std::runtime_error("shader link failed: " + log);
        }
        return program;
    }

    MeshProgram makeMeshProgram(const char* vertex) {
        MeshProgram p;
        p.id = link(vertex, shaders::MeshFragment);
        auto at = [&](const char* name) { return gl.GetUniformLocation(p.id, name); };
        p.viewProjection = at("uViewProjection");
        p.model = at("uModel");
        p.color = at("uColor");
        p.emissive = at("uEmissive");
        p.lightDirection = at("uLightDirection");
        p.joints = at("uJoints");
        p.lit = at("uLit");
        p.eye = at("uEye");
        p.roughness = at("uRoughness");
        p.specular = at("uSpecular");
        p.metallic = at("uMetallic");
        p.ambient = at("uAmbient");
        p.sunDirection = at("uSunDirection");
        p.sunColor = at("uSunColor");
        p.sunShadowOn = at("uSunShadowOn");
        p.sunMatrix = at("uSunMatrix");
        p.sunTexel = at("uSunTexel");
        p.fogColor = at("uFogColor");
        p.fogDensity = at("uFogDensity");
        p.fogFalloff = at("uFogFalloff");
        p.pointCount = at("uPointCount");
        p.pointPositionRadius = at("uPointPositionRadius");
        p.pointColorSlot = at("uPointColorSlot");
        p.cubeTexel = at("uCubeTexel");
        p.emit = at("uEmit");
        p.snap = at("uSnap");
        p.textureSize = at("uTextureSize");
        p.textured = at("uTextured");
        p.affine = at("uAffine");
        // Shadow maps: the cubes on units 1.., the sun's after them.
        gl.UseProgram(p.id);
        gl.Uniform1i(at("uSurface"), 0);
        for (int i = 0; i < shaders::MaxShadowed; i++) gl.Uniform1i(at(("uPointShadow" + std::to_string(i)).c_str()), 1 + i);
        gl.Uniform1i(at("uSunShadow"), 1 + shaders::MaxShadowed);
        return p;
    }

    ShadowProgram makeShadowProgram(const char* vertex, bool cube) {
        ShadowProgram p;
        p.id = link(vertex, cube ? shaders::CubeShadowFragment : shaders::ShadowFragment);
        auto at = [&](const char* name) { return gl.GetUniformLocation(p.id, name); };
        p.viewProjection = at("uViewProjection");
        p.model = at("uModel");
        p.joints = at("uJoints");
        p.lightPosition = at("uLightPosition");
        p.lightRadius = at("uLightRadius");
        return p;
    }

    void use(GLuint program) {
        if (currentProgram == program) return;
        gl.UseProgram(program);
        currentProgram = program;
    }

    void addTriangle(OverlayVertexData a, OverlayVertexData b, OverlayVertexData c) {
        if (batches.empty()) useTexture(textures[0]);
        overlay.push_back(a);
        overlay.push_back(b);
        overlay.push_back(c);
    }

    void record(MeshId mesh, const gfx::Mat4& model, Color color, float emissive, bool silhouette, std::span<const gfx::Mat4> jointSpan) {
        Draw d;
        d.mesh = mesh;
        d.model = model;
        d.color = color;
        d.emissive = emissive;
        d.silhouette = silhouette;
        d.surface = surface;
        if (!jointSpan.empty()) {
            d.jointFirst = static_cast<uint32_t>(joints.size());
            d.jointCount = static_cast<uint32_t>(std::min<size_t>(jointSpan.size(), shaders::MaxJoints));
            joints.insert(joints.end(), jointSpan.begin(), jointSpan.begin() + d.jointCount);
        }
        draws.push_back(d);
    }

    /// The draw's bounding sphere in the world.
    std::pair<gfx::Vec3f, float> bounds(const Draw& d) const {
        const auto& m = d.model.m;
        const float scale = std::max({gfx::length({m[0], m[1], m[2]}), gfx::length({m[4], m[5], m[6]}), gfx::length({m[8], m[9], m[10]})});
        const GpuMesh& mesh = meshes[d.mesh];
        return {{m[12], m[13], m[14]}, mesh.radius * scale * (mesh.skinned ? 1.5f : 1.0f)};
    }

    static bool casts(const Draw& d) { return !d.silhouette && d.color.a == 255 && d.surface.castsShadow; }

    void drawDepth(const Draw& d, bool cube) {
        const GpuMesh& m = meshes[d.mesh];
        const ShadowProgram& p = shadowPrograms[m.skinned ? 1 : 0][cube ? 1 : 0];
        use(p.id);
        if (m.skinned) gl.UniformMatrix4fv(p.joints, static_cast<GLsizei>(d.jointCount), GL_FALSE, joints[d.jointFirst].m.data());
        gl.UniformMatrix4fv(p.model, 1, GL_FALSE, d.model.m.data());
        gl.BindVertexArray(m.vao);
        gl.DrawElements(GL_TRIANGLES, m.indexCount, GL_UNSIGNED_INT, nullptr);
    }

    void setShadowViewProjection(const gfx::Mat4& vp, bool cube, gfx::Vec3f light = {}, float radius = 1) {
        for (const auto& byKind : shadowPrograms) {
            const ShadowProgram& p = byKind[cube ? 1 : 0];
            use(p.id);
            gl.UniformMatrix4fv(p.viewProjection, 1, GL_FALSE, vp.m.data());
            if (cube) {
                gl.Uniform3f(p.lightPosition, light.x, light.y, light.z);
                gl.Uniform1f(p.lightRadius, radius);
            }
        }
    }

    /// Renders the shadow maps; returns the sun's (world to clip), or nullopt without one.
    std::optional<gfx::Mat4> renderShadows(const std::vector<int>& slots) {
        gl.BindFramebuffer(GL_FRAMEBUFFER, shadowFramebuffer);
        gl.DrawBuffer(GL_NONE);
        gl.ReadBuffer(GL_NONE);
        gl.Disable(GL_BLEND);
        gl.Disable(GL_CULL_FACE); // open meshes cast from both sides
        gl.Enable(GL_DEPTH_TEST);
        gl.DepthMask(GL_TRUE);
        gl.DepthFunc(GL_LEQUAL);

        // Point lights: a cube each, distance over radius.
        gl.Viewport(0, 0, CubeShadowSize, CubeShadowSize);
        const int count = std::min<int>(static_cast<int>(lighting.points.size()), shaders::MaxPoints);
        for (int i = 0; i < count; i++) {
            if (slots[static_cast<size_t>(i)] < 0) continue;
            const gfx::PointLight& light = lighting.points[static_cast<size_t>(i)];
            const GLuint cube = cubeShadows[static_cast<size_t>(slots[static_cast<size_t>(i)])];
            const gfx::Mat4 projection = gfx::Mat4::perspective(std::numbers::pi_v<float> / 2, 1, 2, light.radius);
            for (int face = 0; face < 6; face++) {
                gl.FramebufferTexture2D(GL_FRAMEBUFFER, GL_DEPTH_ATTACHMENT, GL_TEXTURE_CUBE_MAP_POSITIVE_X + static_cast<GLenum>(face), cube, 0);
                gl.Clear(GL_DEPTH_BUFFER_BIT);
                const gfx::Vec3f forward = CubeForward[static_cast<size_t>(face)];
                setShadowViewProjection(projection * gfx::Mat4::lookAt(light.position, light.position + forward, CubeUp[static_cast<size_t>(face)]), true,
                                        light.position, light.radius);
                for (const Draw& d : draws) {
                    if (!casts(d)) continue;
                    const auto [center, r] = bounds(d);
                    const gfx::Vec3f to = center - light.position;
                    if (gfx::dot(to, to) > (light.radius + r) * (light.radius + r) || gfx::dot(to, forward) < -r) continue;
                    drawDepth(d, true);
                }
            }
        }

        // The sun: an orthographic map around the camera's focus, its centre snapped to the
        // shadow texels so the edges do not crawl as the camera moves.
        std::optional<gfx::Mat4> sun;
        if (lighting.sunShadow && gfx::dot(lighting.sunColor, lighting.sunColor) > 0) {
            const gfx::Vec3f toSun = gfx::normalize(lighting.sunDirection);
            const gfx::Vec3f up = std::abs(toSun.y) > 0.99f ? gfx::Vec3f{1, 0, 0} : gfx::Vec3f{0, 1, 0};
            const gfx::Vec3f f = toSun * -1.0f, s = gfx::normalize(gfx::cross(f, up)), u = gfx::cross(s, f);
            const float texel = 2 * SunShadowExtent / SunShadowSize;
            const float cx = gfx::dot(focus, s), cy = gfx::dot(focus, u);
            const gfx::Vec3f center = focus + s * (std::round(cx / texel) * texel - cx) + u * (std::round(cy / texel) * texel - cy);
            constexpr float Depth = 6000;
            const gfx::Mat4 vp = gfx::Mat4::orthographic(-SunShadowExtent, SunShadowExtent, -SunShadowExtent, SunShadowExtent, 1, 2 * Depth) *
                                 gfx::Mat4::lookAt(center + toSun * Depth, center, up);
            gl.FramebufferTexture2D(GL_FRAMEBUFFER, GL_DEPTH_ATTACHMENT, GL_TEXTURE_2D, sunShadow, 0);
            gl.Viewport(0, 0, SunShadowSize, SunShadowSize);
            gl.Clear(GL_DEPTH_BUFFER_BIT);
            gl.Enable(GL_POLYGON_OFFSET_FILL);
            gl.PolygonOffset(1.5f, 3.0f);
            setShadowViewProjection(vp, false);
            for (const Draw& d : draws) {
                if (!casts(d)) continue;
                const auto [c, r] = bounds(d);
                const gfx::Vec3f to = c - center;
                if (std::abs(gfx::dot(to, s)) > SunShadowExtent + r || std::abs(gfx::dot(to, u)) > SunShadowExtent + r) continue;
                drawDepth(d, false);
            }
            gl.Disable(GL_POLYGON_OFFSET_FILL);
            sun = vp;
        }
        gl.FramebufferTexture2D(GL_FRAMEBUFFER, GL_DEPTH_ATTACHMENT, GL_TEXTURE_2D, 0, 0);
        return sun;
    }

    void setFrameUniforms(const std::vector<int>& slots, const std::optional<gfx::Mat4>& sun) {
        const gfx::Vec3f light = gfx::normalize({0.45f, 1.0f, 0.2f});
        const int count = std::min<int>(static_cast<int>(lighting.points.size()), shaders::MaxPoints);
        std::vector<float> positionRadius, colorSlot;
        for (int i = 0; i < count; i++) {
            const gfx::PointLight& p = lighting.points[static_cast<size_t>(i)];
            positionRadius.insert(positionRadius.end(), {p.position.x, p.position.y, p.position.z, p.radius});
            colorSlot.insert(colorSlot.end(), {p.color.x * p.intensity, p.color.y * p.intensity, p.color.z * p.intensity, static_cast<float>(slots[static_cast<size_t>(i)])});
        }
        if (lit && lighting.exposure != emitExposure) {
            for (int i = 0; i <= shaders::EmitSteps; i++) emit[static_cast<size_t>(i)] = lighting.emitted(static_cast<float>(i) / shaders::EmitSteps);
            emitExposure = lighting.exposure;
        }
        const gfx::Vec3f toSun = gfx::normalize(lighting.sunDirection);
        for (const MeshProgram* p : {&skinnedProgram, &meshProgram}) {
            use(p->id);
            gl.UniformMatrix4fv(p->viewProjection, 1, GL_FALSE, viewProjection.m.data());
            gl.Uniform3f(p->lightDirection, light.x, light.y, light.z);
            gl.Uniform3f(p->eye, eye.x, eye.y, eye.z);
            gl.Uniform1i(p->lit, lit ? 1 : 0);
            gl.Uniform1i(p->affine, style.affineTextures ? 1 : 0);
            // Square pixels, SnapLines of them from top to bottom.
            const float lines = style.snapVertices ? gfx::RasterStyle::SnapLines * 0.5f : 0.0f;
            gl.Uniform2f(p->snap, std::round(lines * static_cast<float>(width) / static_cast<float>(height)), lines);
            if (!lit) continue;
            gl.Uniform3f(p->ambient, lighting.ambient.x, lighting.ambient.y, lighting.ambient.z);
            gl.Uniform3f(p->sunDirection, toSun.x, toSun.y, toSun.z);
            gl.Uniform3f(p->sunColor, lighting.sunColor.x, lighting.sunColor.y, lighting.sunColor.z);
            gl.Uniform1i(p->sunShadowOn, sun ? 1 : 0);
            if (sun) gl.UniformMatrix4fv(p->sunMatrix, 1, GL_FALSE, sun->m.data());
            gl.Uniform1f(p->sunTexel, 2 * SunShadowExtent / SunShadowSize);
            gl.Uniform3f(p->fogColor, lighting.fogColor.x, lighting.fogColor.y, lighting.fogColor.z);
            gl.Uniform1f(p->fogDensity, lighting.fogDensity);
            gl.Uniform1f(p->fogFalloff, lighting.fogHeightFalloff);
            gl.Uniform1f(p->cubeTexel, 2.0f / CubeShadowSize);
            gl.Uniform1fv(p->emit, static_cast<GLsizei>(emit.size()), emit.data());
            gl.Uniform1i(p->pointCount, count);
            if (count > 0) {
                gl.Uniform4fv(p->pointPositionRadius, count, positionRadius.data());
                gl.Uniform4fv(p->pointColorSlot, count, colorSlot.data());
            }
        }
    }

    void filterSurface(GLuint texture) {
        gl.BindTexture(GL_TEXTURE_2D, texture);
        gl.TexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, static_cast<GLint>(style.nearestTextures ? GL_NEAREST : GL_LINEAR_MIPMAP_LINEAR));
        gl.TexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, static_cast<GLint>(style.nearestTextures ? GL_NEAREST : GL_LINEAR));
        gl.BindTexture(GL_TEXTURE_2D, 0);
    }

    void drawScene() {
        GLuint bound = textures[0]; // plain white, for what has no texture
        gl.BindTexture(GL_TEXTURE_2D, bound);
        for (const Draw& d : draws) {
            const GpuMesh& m = meshes[d.mesh];
            const MeshProgram& p = m.skinned ? skinnedProgram : meshProgram;
            use(p.id);
            if (m.skinned) gl.UniformMatrix4fv(p.joints, static_cast<GLsizei>(d.jointCount), GL_FALSE, joints[d.jointFirst].m.data());
            // Translucent surfaces (shadows, markers, silhouettes) test depth but do not occlude
            // what comes later; silhouettes show only where something is in front.
            gl.DepthMask(d.color.a == 255 ? GL_TRUE : GL_FALSE);
            gl.DepthFunc(d.silhouette ? GL_GREATER : GL_LEQUAL);
            gl.UniformMatrix4fv(p.model, 1, GL_FALSE, d.model.m.data());
            gl.Uniform4f(p.color, channel(d.color.r), channel(d.color.g), channel(d.color.b), channel(d.color.a));
            gl.Uniform1f(p.emissive, d.emissive);
            gl.Uniform1f(p.roughness, d.surface.roughness);
            gl.Uniform1f(p.specular, d.surface.specular);
            gl.Uniform1f(p.metallic, d.surface.metallic);
            const bool textured = style.surfaceTextures && !m.skinned && !d.silhouette && d.surface.texture > 0 && d.surface.texture <= surfaceTextures.size();
            gl.Uniform1i(p.textured, textured ? 1 : 0);
            if (textured) {
                gl.Uniform1f(p.textureSize, d.surface.textureSize);
                if (const GLuint texture = surfaceTextures[d.surface.texture - 1]; texture != bound) {
                    gl.BindTexture(GL_TEXTURE_2D, texture);
                    bound = texture;
                }
            }
            gl.BindVertexArray(m.vao);
            gl.DrawElements(GL_TRIANGLES, m.indexCount, GL_UNSIGNED_INT, nullptr);
        }
        gl.BindTexture(GL_TEXTURE_2D, 0);
        gl.DepthFunc(GL_LEQUAL);
        gl.DepthMask(GL_TRUE);
    }

    void drawScreen() {
        gl.BindVertexArray(screenVao);
        gl.DrawArrays(GL_TRIANGLES, 0, 3);
    }

    /// The bloom chain: down to the smallest level, then back up, each level adding its weighted
    /// image; bloom[0] ends up holding the sum.
    void renderBloom() {
        gl.ActiveTexture(GL_TEXTURE0);
        use(bloomDown.id);
        gl.Uniform1i(bloomDown.source, 0);
        for (size_t level = 0; level < bloom.size(); level++) {
            const Target& from = level == 0 ? scene : bloom[level - 1];
            gl.BindFramebuffer(GL_FRAMEBUFFER, bloom[level].framebuffer);
            gl.Viewport(0, 0, bloom[level].width, bloom[level].height);
            gl.BindTexture(GL_TEXTURE_2D, from.texture);
            gl.Uniform2f(bloomDown.texel, 1.0f / static_cast<float>(from.width), 1.0f / static_cast<float>(from.height));
            gl.Uniform1i(bloomDown.first, level == 0 ? 1 : 0);
            drawScreen();
        }
        // Levels the screen is too small for fold into the smallest one.
        std::array<float, BloomLevels> weights = BloomWeights;
        for (size_t level = bloom.size(); level < weights.size(); level++) weights[bloom.size() - 1] += weights[level];
        use(bloomUp.id);
        gl.Uniform1i(bloomUp.source, 0);
        gl.Enable(GL_BLEND);
        gl.BlendFunc(GL_ONE, GL_SRC_ALPHA);
        for (size_t level = bloom.size() - 1; level-- > 0;) {
            const Target& from = bloom[level + 1];
            gl.BindFramebuffer(GL_FRAMEBUFFER, bloom[level].framebuffer);
            gl.Viewport(0, 0, bloom[level].width, bloom[level].height);
            gl.BindTexture(GL_TEXTURE_2D, from.texture);
            gl.Uniform2f(bloomUp.texel, 1.0f / static_cast<float>(from.width), 1.0f / static_cast<float>(from.height));
            gl.Uniform1f(bloomUp.scale, level + 2 == bloom.size() ? weights[level + 1] : 1.0f);
            gl.Uniform1f(bloomUp.keep, weights[level]);
            drawScreen();
        }
        gl.BlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);
        gl.Disable(GL_BLEND);
    }
};

GlRenderer::GlRenderer(Loader load) : impl_(std::make_unique<Impl>(load)) {
    auto& d = *impl_;
    auto& gl = d.gl;

    d.meshProgram = d.makeMeshProgram(shaders::MeshVertex);
    d.skinnedProgram = d.makeMeshProgram(shaders::SkinnedVertex);
    for (int skinned = 0; skinned < 2; skinned++)
        for (int cube = 0; cube < 2; cube++)
            d.shadowPrograms[skinned][cube] = d.makeShadowProgram(skinned != 0 ? shaders::SkinnedVertex : shaders::MeshVertex, cube != 0);

    d.bloomDown.id = d.link(shaders::ScreenVertex, shaders::BloomDownFragment);
    d.bloomDown.source = gl.GetUniformLocation(d.bloomDown.id, "uSource");
    d.bloomDown.texel = gl.GetUniformLocation(d.bloomDown.id, "uTexel");
    d.bloomDown.first = gl.GetUniformLocation(d.bloomDown.id, "uFirst");
    d.bloomUp.id = d.link(shaders::ScreenVertex, shaders::BloomUpFragment);
    d.bloomUp.source = gl.GetUniformLocation(d.bloomUp.id, "uSource");
    d.bloomUp.texel = gl.GetUniformLocation(d.bloomUp.id, "uTexel");
    d.bloomUp.scale = gl.GetUniformLocation(d.bloomUp.id, "uScale");
    d.bloomUp.keep = gl.GetUniformLocation(d.bloomUp.id, "uKeep");
    auto& c = d.composite;
    c.id = d.link(shaders::ScreenVertex, shaders::CompositeFragment);
    c.scene = gl.GetUniformLocation(c.id, "uScene");
    c.bloom = gl.GetUniformLocation(c.id, "uBloom");
    c.bloomTexel = gl.GetUniformLocation(c.id, "uBloomTexel");
    c.bloomIntensity = gl.GetUniformLocation(c.id, "uBloomIntensity");
    c.exposure = gl.GetUniformLocation(c.id, "uExposure");
    c.vignette = gl.GetUniformLocation(c.id, "uVignette");
    c.viewport = gl.GetUniformLocation(c.id, "uViewport");
    c.lit = gl.GetUniformLocation(c.id, "uLit");

    d.overlayProgram = d.link(shaders::OverlayVertex, shaders::OverlayFragment);
    d.uViewport = gl.GetUniformLocation(d.overlayProgram, "uViewport");
    d.uTexture = gl.GetUniformLocation(d.overlayProgram, "uTexture");

    gl.GenVertexArrays(1, &d.screenVao);
    gl.GenVertexArrays(1, &d.overlayVao);
    gl.GenBuffers(1, &d.overlayVbo);
    gl.BindVertexArray(d.overlayVao);
    gl.BindBuffer(GL_ARRAY_BUFFER, d.overlayVbo);
    gl.EnableVertexAttribArray(0);
    gl.VertexAttribPointer(0, 2, GL_FLOAT, GL_FALSE, sizeof(OverlayVertexData), reinterpret_cast<const void*>(offsetof(OverlayVertexData, x)));
    gl.EnableVertexAttribArray(1);
    gl.VertexAttribPointer(1, 4, GL_FLOAT, GL_FALSE, sizeof(OverlayVertexData), reinterpret_cast<const void*>(offsetof(OverlayVertexData, r)));
    gl.EnableVertexAttribArray(2);
    gl.VertexAttribPointer(2, 2, GL_FLOAT, GL_FALSE, sizeof(OverlayVertexData), reinterpret_cast<const void*>(offsetof(OverlayVertexData, u)));
    gl.BindVertexArray(0);
    d.textures.push_back(0);
    uploadTexture({1, 1, {255, 255, 255, 255}}); // textures[1]: white; moved to [0] below
    d.textures.erase(d.textures.begin());

    // Shadow maps, made once (and always bound, so the samplers never read an empty unit).
    gl.GenFramebuffers(1, &d.shadowFramebuffer);
    d.sunShadow = d.createShadowTexture(GL_TEXTURE_2D, SunShadowSize);
    for (GLuint& cube : d.cubeShadows) cube = d.createShadowTexture(GL_TEXTURE_CUBE_MAP, CubeShadowSize);
    gl.Enable(GL_TEXTURE_CUBE_MAP_SEAMLESS);

    GLint maxSamples = 0;
    gl.GetIntegerv(GL_MAX_SAMPLES, &maxSamples);
    d.samples = std::min<GLint>(4, maxSamples);

    gl.FrontFace(GL_CCW);
    gl.CullFace(GL_BACK);
    gl.BlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);
    gl.DepthFunc(GL_LEQUAL);
}

GlRenderer::~GlRenderer() {
    auto& d = *impl_;
    for (Impl::Target* t : {&d.sceneMs, &d.scene, &d.ldrMs, &d.resolved}) d.destroy(*t);
    for (Impl::Target& t : d.bloom) d.destroy(t);
    for (auto& m : d.meshes) {
        d.gl.DeleteBuffers(1, &m.vbo);
        d.gl.DeleteBuffers(1, &m.ebo);
        d.gl.DeleteVertexArrays(1, &m.vao);
    }
    d.gl.DeleteBuffers(1, &d.overlayVbo);
    d.gl.DeleteVertexArrays(1, &d.overlayVao);
    d.gl.DeleteVertexArrays(1, &d.screenVao);
    for (GLuint t : d.textures) d.gl.DeleteTextures(1, &t);
    for (GLuint t : d.surfaceTextures) d.gl.DeleteTextures(1, &t);
    d.gl.DeleteTextures(1, &d.sunShadow);
    for (GLuint t : d.cubeShadows) d.gl.DeleteTextures(1, &t);
    d.gl.DeleteFramebuffers(1, &d.shadowFramebuffer);
    for (GLuint p : {d.meshProgram.id, d.skinnedProgram.id, d.bloomDown.id, d.bloomUp.id, d.composite.id, d.overlayProgram}) d.gl.DeleteProgram(p);
    for (auto& byKind : d.shadowPrograms)
        for (auto& p : byKind) d.gl.DeleteProgram(p.id);
}

namespace {
template <typename Vertex>
float boundingRadius(const std::vector<Vertex>& vertices) {
    float r = 0;
    for (const Vertex& v : vertices) r = std::max(r, gfx::length({v.position.x, v.position.y, v.position.z}));
    return r;
}
} // namespace

MeshId GlRenderer::uploadMesh(const gfx::MeshData& mesh) {
    auto& d = *impl_;
    auto& gl = d.gl;
    GpuMesh m;
    m.indexCount = static_cast<GLsizei>(mesh.indices.size());
    m.radius = boundingRadius(mesh.vertices);
    gl.GenVertexArrays(1, &m.vao);
    gl.GenBuffers(1, &m.vbo);
    gl.GenBuffers(1, &m.ebo);
    gl.BindVertexArray(m.vao);
    gl.BindBuffer(GL_ARRAY_BUFFER, m.vbo);
    gl.BufferData(GL_ARRAY_BUFFER, static_cast<GLsizeiptr>(mesh.vertices.size() * sizeof(gfx::MeshVertex)), mesh.vertices.data(), GL_STATIC_DRAW);
    gl.BindBuffer(GL_ELEMENT_ARRAY_BUFFER, m.ebo);
    gl.BufferData(GL_ELEMENT_ARRAY_BUFFER, static_cast<GLsizeiptr>(mesh.indices.size() * sizeof(uint32_t)), mesh.indices.data(), GL_STATIC_DRAW);
    gl.EnableVertexAttribArray(0);
    gl.VertexAttribPointer(0, 3, GL_FLOAT, GL_FALSE, sizeof(gfx::MeshVertex), reinterpret_cast<const void*>(offsetof(gfx::MeshVertex, position)));
    gl.EnableVertexAttribArray(1);
    gl.VertexAttribPointer(1, 3, GL_FLOAT, GL_FALSE, sizeof(gfx::MeshVertex), reinterpret_cast<const void*>(offsetof(gfx::MeshVertex, normal)));
    gl.BindVertexArray(0);
    d.meshes.push_back(m);
    return static_cast<MeshId>(d.meshes.size() - 1);
}

void GlRenderer::beginFrame(int width, int height, Color clear, const gfx::Camera& camera) {
    auto& d = *impl_;
    d.width = width;
    d.height = height;
    d.overlay.clear();
    d.batches.clear();
    d.draws.clear();
    d.joints.clear();
    d.surface = {};
    d.lit = false;
    d.clear = clear;
    d.viewProjection = camera.projection(static_cast<float>(width) / static_cast<float>(height)) * camera.view();
    d.eye = camera.eye;
    d.focus = camera.target;
    d.ensureTargets(width, height);
}

void GlRenderer::setLighting(const gfx::Lighting& lighting) {
    impl_->lighting = lighting;
    impl_->lit = true;
}

void GlRenderer::setSurface(const gfx::Surface& surface) { impl_->surface = surface; }

uint32_t GlRenderer::uploadSurfaceTexture(const gfx::Image& image) {
    auto& d = *impl_;
    auto& gl = d.gl;
    if (image.width <= 0 || image.height <= 0 || image.rgba.size() < static_cast<size_t>(image.width) * static_cast<size_t>(image.height) * 4) return 0;
    GLuint texture = 0;
    gl.GenTextures(1, &texture);
    gl.BindTexture(GL_TEXTURE_2D, texture);
    gl.PixelStorei(GL_UNPACK_ALIGNMENT, 1);
    gl.TexImage2D(GL_TEXTURE_2D, 0, static_cast<GLint>(GL_RGBA8), image.width, image.height, 0, GL_RGBA, GL_UNSIGNED_BYTE, image.rgba.data());
    gl.GenerateMipmap(GL_TEXTURE_2D);
    gl.TexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, static_cast<GLint>(GL_REPEAT));
    gl.TexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, static_cast<GLint>(GL_REPEAT));
    d.filterSurface(texture);
    d.surfaceTextures.push_back(texture);
    return static_cast<uint32_t>(d.surfaceTextures.size());
}

void GlRenderer::setRasterStyle(const gfx::RasterStyle& style) {
    auto& d = *impl_;
    d.style = style;
    for (GLuint texture : d.surfaceTextures) d.filterSurface(texture);
}

MeshId GlRenderer::uploadSkinnedMesh(const gfx::SkinnedMeshData& mesh) {
    auto& d = *impl_;
    auto& gl = d.gl;
    GpuMesh m;
    m.skinned = true;
    m.indexCount = static_cast<GLsizei>(mesh.indices.size());
    m.radius = boundingRadius(mesh.vertices);
    gl.GenVertexArrays(1, &m.vao);
    gl.GenBuffers(1, &m.vbo);
    gl.GenBuffers(1, &m.ebo);
    gl.BindVertexArray(m.vao);
    gl.BindBuffer(GL_ARRAY_BUFFER, m.vbo);
    gl.BufferData(GL_ARRAY_BUFFER, static_cast<GLsizeiptr>(mesh.vertices.size() * sizeof(gfx::SkinnedVertex)), mesh.vertices.data(), GL_STATIC_DRAW);
    gl.BindBuffer(GL_ELEMENT_ARRAY_BUFFER, m.ebo);
    gl.BufferData(GL_ELEMENT_ARRAY_BUFFER, static_cast<GLsizeiptr>(mesh.indices.size() * sizeof(uint32_t)), mesh.indices.data(), GL_STATIC_DRAW);
    const auto stride = static_cast<GLsizei>(sizeof(gfx::SkinnedVertex));
    gl.EnableVertexAttribArray(0);
    gl.VertexAttribPointer(0, 3, GL_FLOAT, GL_FALSE, stride, reinterpret_cast<const void*>(offsetof(gfx::SkinnedVertex, position)));
    gl.EnableVertexAttribArray(1);
    gl.VertexAttribPointer(1, 3, GL_FLOAT, GL_FALSE, stride, reinterpret_cast<const void*>(offsetof(gfx::SkinnedVertex, normal)));
    gl.EnableVertexAttribArray(2);
    gl.VertexAttribPointer(2, 4, GL_UNSIGNED_BYTE, GL_TRUE, stride, reinterpret_cast<const void*>(offsetof(gfx::SkinnedVertex, color)));
    gl.EnableVertexAttribArray(3);
    gl.VertexAttribPointer(3, 1, GL_UNSIGNED_BYTE, GL_FALSE, stride, reinterpret_cast<const void*>(offsetof(gfx::SkinnedVertex, joint)));
    gl.BindVertexArray(0);
    d.meshes.push_back(m);
    return static_cast<MeshId>(d.meshes.size() - 1);
}

void GlRenderer::drawSkinned(MeshId mesh, const gfx::Mat4& model, std::span<const gfx::Mat4> joints, Color tint, float emissive) {
    auto& d = *impl_;
    if (mesh >= d.meshes.size() || !d.meshes[mesh].skinned || joints.empty()) return;
    d.record(mesh, model, tint, emissive, false, joints);
}

void GlRenderer::drawSkinnedSilhouette(MeshId mesh, const gfx::Mat4& model, std::span<const gfx::Mat4> joints, Color color) {
    auto& d = *impl_;
    if (mesh >= d.meshes.size() || !d.meshes[mesh].skinned || joints.empty()) return;
    d.record(mesh, model, {color.r, color.g, color.b, color.a == 255 ? uint8_t{254} : color.a}, 1, true, joints);
}

void GlRenderer::drawMesh(MeshId mesh, const gfx::Mat4& model, Color color, float emissive) {
    auto& d = *impl_;
    if (mesh >= d.meshes.size() || d.meshes[mesh].skinned) return;
    d.record(mesh, model, color, emissive, false, {});
}

void GlRenderer::drawSilhouette(MeshId mesh, const gfx::Mat4& model, Color color) {
    auto& d = *impl_;
    if (mesh >= d.meshes.size() || d.meshes[mesh].skinned) return;
    d.record(mesh, model, {color.r, color.g, color.b, color.a == 255 ? uint8_t{254} : color.a}, 1, true, {}); // translucent: no depth write
}

void GlRenderer::fillRect(float x, float y, float width, float height, Color color) {
    if (width <= 0 || height <= 0) return;
    impl_->useTexture(impl_->textures[0]);
    const float r = channel(color.r), g = channel(color.g), b = channel(color.b), a = channel(color.a);
    const OverlayVertexData tl{x, y, r, g, b, a}, tr{x + width, y, r, g, b, a};
    const OverlayVertexData bl{x, y + height, r, g, b, a}, br{x + width, y + height, r, g, b, a};
    impl_->addTriangle(tl, bl, br);
    impl_->addTriangle(tl, br, tr);
}

void GlRenderer::fillCircle(float centerX, float centerY, float radius, Color color) {
    if (radius <= 0) return;
    impl_->useTexture(impl_->textures[0]);
    const float r = channel(color.r), g = channel(color.g), b = channel(color.b), a = channel(color.a);
    const int segments = std::max(12, static_cast<int>(radius * 1.5f));
    const OverlayVertexData center{centerX, centerY, r, g, b, a};
    for (int i = 0; i < segments; i++) {
        const float a0 = 2 * std::numbers::pi_v<float> * static_cast<float>(i) / static_cast<float>(segments);
        const float a1 = 2 * std::numbers::pi_v<float> * static_cast<float>(i + 1) / static_cast<float>(segments);
        impl_->addTriangle(center, {centerX + std::cos(a0) * radius, centerY + std::sin(a0) * radius, r, g, b, a},
                           {centerX + std::cos(a1) * radius, centerY + std::sin(a1) * radius, r, g, b, a});
    }
}

TextureId GlRenderer::uploadTexture(const gfx::Image& image) {
    auto& d = *impl_;
    auto& gl = d.gl;
    if (image.width <= 0 || image.height <= 0 || image.rgba.size() < static_cast<size_t>(image.width) * static_cast<size_t>(image.height) * 4) return 0;
    GLuint texture = 0;
    gl.GenTextures(1, &texture);
    gl.BindTexture(GL_TEXTURE_2D, texture);
    gl.PixelStorei(GL_UNPACK_ALIGNMENT, 1);
    gl.TexImage2D(GL_TEXTURE_2D, 0, static_cast<GLint>(GL_RGBA8), image.width, image.height, 0, GL_RGBA, GL_UNSIGNED_BYTE, image.rgba.data());
    gl.TexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, static_cast<GLint>(GL_NEAREST));
    gl.TexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, static_cast<GLint>(GL_NEAREST));
    gl.TexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, static_cast<GLint>(GL_CLAMP_TO_EDGE));
    gl.TexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, static_cast<GLint>(GL_CLAMP_TO_EDGE));
    gl.BindTexture(GL_TEXTURE_2D, 0);
    d.textures.push_back(texture);
    return static_cast<TextureId>(d.textures.size() - 1);
}

void GlRenderer::drawImage(TextureId texture, float x, float y, float width, float height, float u0, float v0, float u1, float v1, Color tint) {
    auto& d = *impl_;
    if (texture == 0 || texture >= d.textures.size() || width <= 0 || height <= 0) return;
    d.useTexture(d.textures[texture]);
    const float r = channel(tint.r), g = channel(tint.g), b = channel(tint.b), a = channel(tint.a);
    const OverlayVertexData tl{x, y, r, g, b, a, u0, v0}, tr{x + width, y, r, g, b, a, u1, v0};
    const OverlayVertexData bl{x, y + height, r, g, b, a, u0, v1}, br{x + width, y + height, r, g, b, a, u1, v1};
    d.overlay.push_back(tl);
    d.overlay.push_back(bl);
    d.overlay.push_back(br);
    d.overlay.push_back(tl);
    d.overlay.push_back(br);
    d.overlay.push_back(tr);
}

void GlRenderer::finishFrame() {
    auto& d = *impl_;
    auto& gl = d.gl;

    // Shadow slots: the first lights that ask for one.
    const int count = std::min<int>(static_cast<int>(d.lighting.points.size()), shaders::MaxPoints);
    std::vector<int> slots(static_cast<size_t>(std::max(count, 0)), -1);
    std::optional<gfx::Mat4> sun;
    if (d.lit) {
        int next = 0;
        for (int i = 0; i < count && next < shaders::MaxShadowed; i++)
            if (d.lighting.points[static_cast<size_t>(i)].castsShadow) slots[static_cast<size_t>(i)] = next++;
        if (!d.draws.empty()) sun = d.renderShadows(slots);
    }

    // The scene, in linear radiance when lit; a lit frame's background is the fog.
    gl.BindFramebuffer(GL_FRAMEBUFFER, d.sceneMs.framebuffer);
    gl.DrawBuffer(GL_COLOR_ATTACHMENT0);
    gl.Viewport(0, 0, d.width, d.height);
    if (d.lit)
        gl.ClearColor(d.lighting.fogColor.x, d.lighting.fogColor.y, d.lighting.fogColor.z, 1);
    else
        gl.ClearColor(channel(d.clear.r), channel(d.clear.g), channel(d.clear.b), 1);
    gl.DepthMask(GL_TRUE);
    gl.Clear(GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT);
    gl.Enable(GL_DEPTH_TEST);
    gl.Enable(GL_CULL_FACE);
    gl.Enable(GL_BLEND);
    gl.Enable(GL_MULTISAMPLE);
    for (size_t i = 0; i < d.cubeShadows.size(); i++) {
        gl.ActiveTexture(GL_TEXTURE0 + 1 + static_cast<GLenum>(i));
        gl.BindTexture(GL_TEXTURE_CUBE_MAP, d.cubeShadows[i]);
    }
    gl.ActiveTexture(GL_TEXTURE0 + 1 + shaders::MaxShadowed);
    gl.BindTexture(GL_TEXTURE_2D, d.sunShadow);
    gl.ActiveTexture(GL_TEXTURE0);
    d.setFrameUniforms(slots, sun);
    d.drawScene();

    // Resolve, then bloom.
    gl.Disable(GL_DEPTH_TEST);
    gl.Disable(GL_CULL_FACE);
    gl.Disable(GL_BLEND);
    gl.BindFramebuffer(GL_READ_FRAMEBUFFER, d.sceneMs.framebuffer);
    gl.BindFramebuffer(GL_DRAW_FRAMEBUFFER, d.scene.framebuffer);
    gl.BlitFramebuffer(0, 0, d.width, d.height, 0, 0, d.width, d.height, GL_COLOR_BUFFER_BIT, GL_NEAREST);
    const bool bloom = d.lit && d.lighting.bloom > 0 && d.bloom.size() >= 2;
    if (bloom) d.renderBloom();

    // Composite: bloom, exposure, vignette, tone curve, sRGB (or the plain look as it is).
    gl.BindFramebuffer(GL_FRAMEBUFFER, d.ldrMs.framebuffer);
    gl.Viewport(0, 0, d.width, d.height);
    d.use(d.composite.id);
    gl.ActiveTexture(GL_TEXTURE0);
    gl.BindTexture(GL_TEXTURE_2D, d.scene.texture);
    gl.Uniform1i(d.composite.scene, 0);
    gl.ActiveTexture(GL_TEXTURE0 + 1);
    gl.BindTexture(GL_TEXTURE_2D, d.bloom.empty() ? 0 : d.bloom[0].texture);
    gl.Uniform1i(d.composite.bloom, 1);
    gl.ActiveTexture(GL_TEXTURE0);
    if (!d.bloom.empty())
        gl.Uniform2f(d.composite.bloomTexel, 1.0f / static_cast<float>(d.bloom[0].width), 1.0f / static_cast<float>(d.bloom[0].height));
    gl.Uniform1f(d.composite.bloomIntensity, bloom ? d.lighting.bloom : 0.0f);
    gl.Uniform1f(d.composite.exposure, d.lighting.exposure);
    gl.Uniform1f(d.composite.vignette, d.lighting.vignette);
    gl.Uniform2f(d.composite.viewport, static_cast<float>(d.width), static_cast<float>(d.height));
    gl.Uniform1i(d.composite.lit, d.lit ? 1 : 0);
    d.drawScreen();

    // The overlay, on top.
    gl.Enable(GL_BLEND);
    if (!d.overlay.empty()) {
        d.use(d.overlayProgram);
        gl.Uniform2f(d.uViewport, static_cast<float>(d.width), static_cast<float>(d.height));
        gl.BindVertexArray(d.overlayVao);
        gl.BindBuffer(GL_ARRAY_BUFFER, d.overlayVbo);
        gl.BufferData(GL_ARRAY_BUFFER, static_cast<GLsizeiptr>(d.overlay.size() * sizeof(OverlayVertexData)), d.overlay.data(), GL_STREAM_DRAW);
        gl.Uniform1i(d.uTexture, 0);
        for (size_t i = 0; i < d.batches.size(); i++) {
            const size_t end = i + 1 < d.batches.size() ? d.batches[i + 1].first : d.overlay.size();
            if (end <= d.batches[i].first) continue;
            gl.BindTexture(GL_TEXTURE_2D, d.batches[i].texture);
            gl.DrawArrays(GL_TRIANGLES, static_cast<GLint>(d.batches[i].first), static_cast<GLsizei>(end - d.batches[i].first));
        }
    }
    gl.BindTexture(GL_TEXTURE_2D, 0);
    gl.BindVertexArray(0);

    // Resolve the samples, then copy to the window.
    gl.BindFramebuffer(GL_READ_FRAMEBUFFER, d.ldrMs.framebuffer);
    gl.BindFramebuffer(GL_DRAW_FRAMEBUFFER, d.resolved.framebuffer);
    gl.BlitFramebuffer(0, 0, d.width, d.height, 0, 0, d.width, d.height, GL_COLOR_BUFFER_BIT, GL_NEAREST);
    gl.BindFramebuffer(GL_READ_FRAMEBUFFER, d.resolved.framebuffer);
    gl.BindFramebuffer(GL_DRAW_FRAMEBUFFER, 0);
    gl.BlitFramebuffer(0, 0, d.width, d.height, 0, 0, d.width, d.height, GL_COLOR_BUFFER_BIT, GL_NEAREST);
    gl.BindFramebuffer(GL_FRAMEBUFFER, 0);
}

std::vector<uint8_t> GlRenderer::readPixelsBgra() const {
    auto& d = *impl_;
    const auto w = static_cast<size_t>(d.width), h = static_cast<size_t>(d.height);
    std::vector<uint8_t> bottomUp(w * h * 4);
    d.gl.BindFramebuffer(GL_READ_FRAMEBUFFER, d.resolved.framebuffer);
    d.gl.ReadBuffer(GL_COLOR_ATTACHMENT0);
    d.gl.PixelStorei(GL_PACK_ALIGNMENT, 1);
    d.gl.ReadPixels(0, 0, d.width, d.height, GL_BGRA, GL_UNSIGNED_BYTE, bottomUp.data());
    d.gl.BindFramebuffer(GL_READ_FRAMEBUFFER, 0);

    std::vector<uint8_t> topDown(bottomUp.size());
    const size_t stride = w * 4;
    for (size_t row = 0; row < h; row++)
        std::copy_n(bottomUp.data() + (h - 1 - row) * stride, stride, topDown.data() + row * stride);
    for (size_t i = 3; i < topDown.size(); i += 4) topDown[i] = 255; // the window is opaque
    return topDown;
}

} // namespace bg::sdl
