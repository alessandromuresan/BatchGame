#include "gl_renderer.hpp"

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <numbers>
#include <stdexcept>
#include <string>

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

constexpr GLenum GL_COLOR_BUFFER_BIT = 0x4000, GL_DEPTH_BUFFER_BIT = 0x0100;
constexpr GLenum GL_DEPTH_TEST = 0x0B71, GL_BLEND = 0x0BE2, GL_CULL_FACE = 0x0B44, GL_MULTISAMPLE = 0x809D;
constexpr GLenum GL_SRC_ALPHA = 0x0302, GL_ONE_MINUS_SRC_ALPHA = 0x0303, GL_LEQUAL = 0x0203, GL_GREATER = 0x0204, GL_BACK = 0x0405, GL_CCW = 0x0901;
constexpr GLenum GL_TRIANGLES = 0x0004, GL_UNSIGNED_INT = 0x1405, GL_FLOAT = 0x1406, GL_UNSIGNED_BYTE = 0x1401;
constexpr GLenum GL_ARRAY_BUFFER = 0x8892, GL_ELEMENT_ARRAY_BUFFER = 0x8893, GL_STATIC_DRAW = 0x88E4, GL_STREAM_DRAW = 0x88E0;
constexpr GLenum GL_VERTEX_SHADER = 0x8B31, GL_FRAGMENT_SHADER = 0x8B30, GL_COMPILE_STATUS = 0x8B81, GL_LINK_STATUS = 0x8B82;
constexpr GLenum GL_BGRA = 0x80E1, GL_PACK_ALIGNMENT = 0x0D05;
constexpr GLenum GL_FRAMEBUFFER = 0x8D40, GL_READ_FRAMEBUFFER = 0x8CA8, GL_DRAW_FRAMEBUFFER = 0x8CA9, GL_RENDERBUFFER = 0x8D41;
constexpr GLenum GL_COLOR_ATTACHMENT0 = 0x8CE0, GL_DEPTH_ATTACHMENT = 0x8D00, GL_FRAMEBUFFER_COMPLETE = 0x8CD5;
constexpr GLenum GL_RGBA8 = 0x8058, GL_DEPTH_COMPONENT24 = 0x81A6, GL_NEAREST = 0x2600, GL_MAX_SAMPLES = 0x8D57;
constexpr GLenum GL_TEXTURE_2D = 0x0DE1, GL_TEXTURE0 = 0x84C0, GL_RGBA = 0x1908, GL_UNPACK_ALIGNMENT = 0x0CF5;
constexpr GLenum GL_TEXTURE_MIN_FILTER = 0x2801, GL_TEXTURE_MAG_FILTER = 0x2800, GL_TEXTURE_WRAP_S = 0x2802, GL_TEXTURE_WRAP_T = 0x2803, GL_CLAMP_TO_EDGE = 0x812F;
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
    X(void, PixelStorei, GLenum, GLint)                                                             \
    X(void, ReadBuffer, GLenum)                                                                     \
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
    X(void, Uniform3fv, GLint, GLsizei, const GLfloat*)                                             \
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
    X(void, GenRenderbuffers, GLsizei, GLuint*)                                                     \
    X(void, DeleteRenderbuffers, GLsizei, const GLuint*)                                            \
    X(void, BindRenderbuffer, GLenum, GLuint)                                                       \
    X(void, RenderbufferStorageMultisample, GLenum, GLsizei, GLenum, GLsizei, GLsizei)              \
    X(void, BlitFramebuffer, GLint, GLint, GLint, GLint, GLint, GLint, GLint, GLint, GLbitfield, GLenum)                  \
    X(void, GenTextures, GLsizei, GLuint*)                                                          \
    X(void, DeleteTextures, GLsizei, const GLuint*)                                                 \
    X(void, BindTexture, GLenum, GLuint)                                                            \
    X(void, ActiveTexture, GLenum)                                                                  \
    X(void, TexParameteri, GLenum, GLenum, GLint)                                                   \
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

// ---- Shaders ---------------------------------------------------------------------------------
constexpr const char* MeshVertex = R"(#version 330 core
layout(location = 0) in vec3 aPosition;
layout(location = 1) in vec3 aNormal;
uniform mat4 uViewProjection;
uniform mat4 uModel;
out vec3 vNormal;
out vec3 vWorld;
out vec4 vColor;
void main() {
    vNormal = transpose(inverse(mat3(uModel))) * aNormal; // correct under non-uniform scaling
    vec4 world = uModel * vec4(aPosition, 1.0);
    vWorld = world.xyz;
    vColor = vec4(1.0);
    gl_Position = uViewProjection * world;
}
)";

constexpr int MaxJoints = 80;

constexpr const char* SkinnedVertex = R"(#version 330 core
layout(location = 0) in vec3 aPosition;
layout(location = 1) in vec3 aNormal;
layout(location = 2) in vec4 aColor;
layout(location = 3) in float aJoint;
uniform mat4 uViewProjection;
uniform mat4 uModel;
uniform mat4 uJoints[80];
out vec3 vNormal;
out vec3 vWorld;
out vec4 vColor;
void main() {
    mat4 skin = uModel * uJoints[int(aJoint + 0.5)];
    vec4 world = skin * vec4(aPosition, 1.0);
    vWorld = world.xyz;
    vNormal = mat3(skin) * aNormal; // joints are rigid, the model scale uniform
    vColor = aColor;
    gl_Position = uViewProjection * world;
}
)";

constexpr const char* MeshFragment = R"(#version 330 core
in vec3 vNormal;
in vec3 vWorld;
in vec4 vColor;
uniform vec4 uColor;
uniform float uEmissive;
uniform vec3 uLightDirection; // toward the light (plain look)
uniform int uLit;
uniform vec3 uEye;
uniform vec3 uAmbient;
uniform vec3 uSunDirection;
uniform vec3 uSunColor;
uniform vec3 uFogColor;
uniform float uFogDensity;
uniform float uFogFalloff;
uniform float uExposure;
uniform float uVignette;
uniform vec2 uViewport;
uniform int uPointCount;
uniform vec3 uPointPosition[32];
uniform vec3 uPointColor[32]; // colour * candela
uniform float uPointRadius[32];
out vec4 fragColor;

vec3 curve(vec3 x) { // exposure, a filmic tone curve, sRGB
    x *= uExposure;
    return pow(clamp((x * (2.51 * x + 0.03)) / (x * (2.43 * x + 0.59) + 0.14), 0.0, 1.0), vec3(1.0 / 2.2));
}

void main() {
    vec4 base = uColor * vColor;
    vec3 n = normalize(vNormal);
    if (uLit == 0) {
        float diffuse = max(dot(n, uLightDirection), 0.0);
        float sky = 0.5 + 0.5 * n.y;                    // a little more light from above than below
        float lit = 0.28 + 0.14 * sky + 0.62 * diffuse;
        fragColor = vec4(base.rgb * mix(lit, 1.0, uEmissive), base.a);
        return;
    }
    vec3 albedo = pow(base.rgb, vec3(2.2));
    vec3 illuminance = uAmbient + uSunColor * max(dot(n, uSunDirection), 0.0);
    for (int i = 0; i < uPointCount; i++) {
        vec3 toLight = uPointPosition[i] - vWorld;
        float d = length(toLight);
        float r = uPointRadius[i];
        if (d >= r) continue;
        float window = clamp(1.0 - pow(d / r, 4.0), 0.0, 1.0);
        float metres = d / 100.0;
        // Inverse square, softened up close (the original's lights read as broad and soft).
        illuminance += uPointColor[i] * (window * window / (metres * metres + 2.0)) * max(dot(n, toLight / max(d, 0.001)), 0.0);
    }
    vec3 color = mix(curve(albedo * illuminance / 3.14159), base.rgb, uEmissive);

    // Exponential height fog along the view ray.
    vec3 ray = vWorld - uEye;
    float len = length(ray);
    float falloff = uFogFalloff / 1000.0;
    float k = falloff * ray.y;
    float h = abs(k) > 0.0001 ? (1.0 - exp(-k)) / k : 1.0;
    float fog = 1.0 - exp(-(uFogDensity / 1000.0) * exp(-falloff * uEye.y) * len * h);
    color = mix(color, curve(uFogColor), clamp(fog, 0.0, 1.0));
    // Vignette: darker toward the corners.
    vec2 centered = gl_FragCoord.xy / uViewport * 2.0 - 1.0;
    color *= 1.0 - uVignette * 0.5 * clamp(dot(centered, centered) * 0.5, 0.0, 1.0);
    fragColor = vec4(color, base.a);
}
)";

constexpr const char* OverlayVertex = R"(#version 330 core
layout(location = 0) in vec2 aPixel;
layout(location = 1) in vec4 aColor;
layout(location = 2) in vec2 aUv;
uniform vec2 uViewport;
out vec4 vColor;
out vec2 vUv;
void main() {
    vColor = aColor;
    vUv = aUv;
    gl_Position = vec4(aPixel.x / uViewport.x * 2.0 - 1.0, 1.0 - aPixel.y / uViewport.y * 2.0, 0.0, 1.0);
}
)";

constexpr const char* OverlayFragment = R"(#version 330 core
in vec4 vColor;
in vec2 vUv;
uniform sampler2D uTexture;
out vec4 fragColor;
void main() { fragColor = vColor * texture(uTexture, vUv); }
)";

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
};

float channel(uint8_t c) { return static_cast<float>(c) / 255.0f; }

} // namespace

struct GlRenderer::Impl {
    Gl gl;
    /// The uniforms both mesh programs share (static and skinned).
    struct MeshProgram {
        GLuint id = 0;
        GLint viewProjection = -1, model = -1, color = -1, emissive = -1, lightDirection = -1, joints = -1;
        GLint lit = -1, eye = -1, ambient = -1, sunDirection = -1, sunColor = -1, fogColor = -1, fogDensity = -1, fogFalloff = -1, exposure = -1;
        GLint pointCount = -1, pointPosition = -1, pointColor = -1, pointRadius = -1, vignette = -1, viewport = -1;
    };
    MeshProgram meshProgram, skinnedProgram;
    GLuint currentProgram = 0;
    gfx::Vec3f eye{};
    GLuint overlayProgram = 0;
    GLint uViewport = -1;
    GLuint overlayVao = 0, overlayVbo = 0;
    GLint uTexture = -1;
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

    void useTexture(GLuint texture) {
        if (batches.empty() || batches.back().texture != texture) batches.push_back({texture, overlay.size()});
    }
    gfx::Mat4 viewProjection = gfx::Mat4::identity();
    int width = 1, height = 1;

    // The scene renders offscreen: a multisampled target, resolved into a plain one that is
    // copied to the window and read for screenshots. The window's own pixels are undefined
    // wherever it is covered, so they are never read back.
    struct Target {
        GLuint framebuffer = 0, color = 0, depth = 0;
    };
    Target scene, resolved;
    int targetWidth = 0, targetHeight = 0;
    GLint samples = 0;

    void destroy(Target& t) {
        if (t.framebuffer != 0) gl.DeleteFramebuffers(1, &t.framebuffer);
        if (t.color != 0) gl.DeleteRenderbuffers(1, &t.color);
        if (t.depth != 0) gl.DeleteRenderbuffers(1, &t.depth);
        t = {};
    }

    Target create(int w, int h, GLint sampleCount, bool withDepth) {
        Target t;
        gl.GenFramebuffers(1, &t.framebuffer);
        gl.BindFramebuffer(GL_FRAMEBUFFER, t.framebuffer);
        gl.GenRenderbuffers(1, &t.color);
        gl.BindRenderbuffer(GL_RENDERBUFFER, t.color);
        gl.RenderbufferStorageMultisample(GL_RENDERBUFFER, sampleCount, GL_RGBA8, w, h);
        gl.FramebufferRenderbuffer(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_RENDERBUFFER, t.color);
        if (withDepth) {
            gl.GenRenderbuffers(1, &t.depth);
            gl.BindRenderbuffer(GL_RENDERBUFFER, t.depth);
            gl.RenderbufferStorageMultisample(GL_RENDERBUFFER, sampleCount, GL_DEPTH_COMPONENT24, w, h);
            gl.FramebufferRenderbuffer(GL_FRAMEBUFFER, GL_DEPTH_ATTACHMENT, GL_RENDERBUFFER, t.depth);
        }
        if (gl.CheckFramebufferStatus(GL_FRAMEBUFFER) != GL_FRAMEBUFFER_COMPLETE) throw std::runtime_error("offscreen framebuffer incomplete");
        return t;
    }

    void ensureTargets(int w, int h) {
        if (w == targetWidth && h == targetHeight) return;
        destroy(scene);
        destroy(resolved);
        scene = create(w, h, samples, true);
        resolved = create(w, h, 0, false);
        targetWidth = w;
        targetHeight = h;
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
        p.id = link(vertex, MeshFragment);
        auto at = [&](const char* name) { return gl.GetUniformLocation(p.id, name); };
        p.viewProjection = at("uViewProjection");
        p.model = at("uModel");
        p.color = at("uColor");
        p.emissive = at("uEmissive");
        p.lightDirection = at("uLightDirection");
        p.joints = at("uJoints");
        p.lit = at("uLit");
        p.eye = at("uEye");
        p.ambient = at("uAmbient");
        p.sunDirection = at("uSunDirection");
        p.sunColor = at("uSunColor");
        p.fogColor = at("uFogColor");
        p.fogDensity = at("uFogDensity");
        p.fogFalloff = at("uFogFalloff");
        p.exposure = at("uExposure");
        p.pointCount = at("uPointCount");
        p.vignette = at("uVignette");
        p.viewport = at("uViewport");
        p.pointPosition = at("uPointPosition");
        p.pointColor = at("uPointColor");
        p.pointRadius = at("uPointRadius");
        return p;
    }

    void use(const MeshProgram& p) {
        if (currentProgram == p.id) return;
        gl.UseProgram(p.id);
        currentProgram = p.id;
    }

    void addTriangle(OverlayVertexData a, OverlayVertexData b, OverlayVertexData c) {
        if (batches.empty()) useTexture(textures[0]);
        overlay.push_back(a);
        overlay.push_back(b);
        overlay.push_back(c);
    }
};

GlRenderer::GlRenderer(Loader load) : impl_(std::make_unique<Impl>(load)) {
    auto& d = *impl_;
    auto& gl = d.gl;

    d.meshProgram = d.makeMeshProgram(MeshVertex);
    d.skinnedProgram = d.makeMeshProgram(SkinnedVertex);

    d.overlayProgram = d.link(OverlayVertex, OverlayFragment);
    d.uViewport = gl.GetUniformLocation(d.overlayProgram, "uViewport");
    d.uTexture = gl.GetUniformLocation(d.overlayProgram, "uTexture");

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
    d.destroy(d.scene);
    d.destroy(d.resolved);
    for (auto& m : d.meshes) {
        d.gl.DeleteBuffers(1, &m.vbo);
        d.gl.DeleteBuffers(1, &m.ebo);
        d.gl.DeleteVertexArrays(1, &m.vao);
    }
    d.gl.DeleteBuffers(1, &d.overlayVbo);
    d.gl.DeleteVertexArrays(1, &d.overlayVao);
    for (GLuint t : d.textures) d.gl.DeleteTextures(1, &t);
    d.gl.DeleteProgram(d.meshProgram.id);
    d.gl.DeleteProgram(d.skinnedProgram.id);
    d.gl.DeleteProgram(d.overlayProgram);
}

MeshId GlRenderer::uploadMesh(const gfx::MeshData& mesh) {
    auto& d = *impl_;
    auto& gl = d.gl;
    GpuMesh m;
    m.indexCount = static_cast<GLsizei>(mesh.indices.size());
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
    auto& gl = d.gl;
    d.width = width;
    d.height = height;
    d.overlay.clear();
    d.batches.clear();
    d.viewProjection = camera.projection(static_cast<float>(width) / static_cast<float>(height)) * camera.view();

    d.ensureTargets(width, height);
    gl.BindFramebuffer(GL_FRAMEBUFFER, d.scene.framebuffer);
    gl.Viewport(0, 0, width, height);
    gl.ClearColor(channel(clear.r), channel(clear.g), channel(clear.b), 1);
    gl.DepthMask(GL_TRUE);
    gl.Clear(GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT);
    gl.Enable(GL_DEPTH_TEST);
    gl.Enable(GL_CULL_FACE);
    gl.Enable(GL_BLEND);
    gl.Enable(GL_MULTISAMPLE);

    d.eye = camera.eye;
    const gfx::Vec3f light = gfx::normalize({0.45f, 1.0f, 0.2f});
    for (const Impl::MeshProgram* p : {&d.skinnedProgram, &d.meshProgram}) {
        gl.UseProgram(p->id);
        gl.UniformMatrix4fv(p->viewProjection, 1, GL_FALSE, d.viewProjection.m.data());
        gl.Uniform3f(p->lightDirection, light.x, light.y, light.z);
        gl.Uniform3f(p->eye, camera.eye.x, camera.eye.y, camera.eye.z);
        gl.Uniform1i(p->lit, 0);
    }
    d.currentProgram = d.meshProgram.id;
}

void GlRenderer::setLighting(const gfx::Lighting& lighting) {
    auto& d = *impl_;
    auto& gl = d.gl;
    const int count = std::min<int>(static_cast<int>(lighting.points.size()), gfx::Lighting::MaxPointLights);
    std::vector<float> positions, colors, radii;
    for (int i = 0; i < count; i++) {
        const gfx::PointLight& p = lighting.points[static_cast<size_t>(i)];
        positions.insert(positions.end(), {p.position.x, p.position.y, p.position.z});
        colors.insert(colors.end(), {p.color.x * p.intensity, p.color.y * p.intensity, p.color.z * p.intensity});
        radii.push_back(p.radius);
    }
    const gfx::Vec3f sun = gfx::normalize(lighting.sunDirection);
    for (const Impl::MeshProgram* p : {&d.skinnedProgram, &d.meshProgram}) {
        gl.UseProgram(p->id);
        gl.Uniform1i(p->lit, 1);
        gl.Uniform3f(p->ambient, lighting.ambient.x, lighting.ambient.y, lighting.ambient.z);
        gl.Uniform3f(p->sunDirection, sun.x, sun.y, sun.z);
        gl.Uniform3f(p->sunColor, lighting.sunColor.x, lighting.sunColor.y, lighting.sunColor.z);
        gl.Uniform3f(p->fogColor, lighting.fogColor.x, lighting.fogColor.y, lighting.fogColor.z);
        gl.Uniform1f(p->fogDensity, lighting.fogDensity);
        gl.Uniform1f(p->fogFalloff, lighting.fogHeightFalloff);
        gl.Uniform1f(p->exposure, lighting.exposure);
        gl.Uniform1f(p->vignette, lighting.vignette);
        gl.Uniform2f(p->viewport, static_cast<float>(d.width), static_cast<float>(d.height));
        gl.Uniform1i(p->pointCount, count);
        if (count > 0) {
            gl.Uniform3fv(p->pointPosition, count, positions.data());
            gl.Uniform3fv(p->pointColor, count, colors.data());
            gl.Uniform1fv(p->pointRadius, count, radii.data());
        }
    }
    d.currentProgram = d.meshProgram.id;
}

MeshId GlRenderer::uploadSkinnedMesh(const gfx::SkinnedMeshData& mesh) {
    auto& d = *impl_;
    auto& gl = d.gl;
    GpuMesh m;
    m.skinned = true;
    m.indexCount = static_cast<GLsizei>(mesh.indices.size());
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
    const GpuMesh& m = d.meshes[mesh];
    d.use(d.skinnedProgram);
    const auto count = static_cast<GLsizei>(std::min<size_t>(joints.size(), MaxJoints));
    d.gl.UniformMatrix4fv(d.skinnedProgram.joints, count, GL_FALSE, joints.data()->m.data());
    d.gl.DepthMask(tint.a == 255 ? GL_TRUE : GL_FALSE);
    d.gl.UniformMatrix4fv(d.skinnedProgram.model, 1, GL_FALSE, model.m.data());
    d.gl.Uniform4f(d.skinnedProgram.color, channel(tint.r), channel(tint.g), channel(tint.b), channel(tint.a));
    d.gl.Uniform1f(d.skinnedProgram.emissive, emissive);
    d.gl.BindVertexArray(m.vao);
    d.gl.DrawElements(GL_TRIANGLES, m.indexCount, GL_UNSIGNED_INT, nullptr);
}

void GlRenderer::drawSkinnedSilhouette(MeshId mesh, const gfx::Mat4& model, std::span<const gfx::Mat4> joints, Color color) {
    auto& d = *impl_;
    d.gl.DepthFunc(GL_GREATER);
    drawSkinned(mesh, model, joints, {color.r, color.g, color.b, color.a == 255 ? uint8_t{254} : color.a}, 1);
    d.gl.DepthFunc(GL_LEQUAL);
}

void GlRenderer::drawMesh(MeshId mesh, const gfx::Mat4& model, Color color, float emissive) {
    auto& d = *impl_;
    if (mesh >= d.meshes.size() || d.meshes[mesh].skinned) return;
    const GpuMesh& m = d.meshes[mesh];
    d.use(d.meshProgram);
    // Translucent surfaces (shadows, markers) test depth but do not occlude what comes later.
    d.gl.DepthMask(color.a == 255 ? GL_TRUE : GL_FALSE);
    d.gl.UniformMatrix4fv(d.meshProgram.model, 1, GL_FALSE, model.m.data());
    d.gl.Uniform4f(d.meshProgram.color, channel(color.r), channel(color.g), channel(color.b), channel(color.a));
    d.gl.Uniform1f(d.meshProgram.emissive, emissive);
    d.gl.BindVertexArray(m.vao);
    d.gl.DrawElements(GL_TRIANGLES, m.indexCount, GL_UNSIGNED_INT, nullptr);
}

void GlRenderer::drawSilhouette(MeshId mesh, const gfx::Mat4& model, Color color) {
    auto& d = *impl_;
    d.gl.DepthFunc(GL_GREATER); // only the parts behind something
    drawMesh(mesh, model, {color.r, color.g, color.b, color.a == 255 ? uint8_t{254} : color.a}, 1); // translucent: no depth write
    d.gl.DepthFunc(GL_LEQUAL);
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
    gl.BindVertexArray(0);
    if (!d.overlay.empty()) {
        gl.Disable(GL_DEPTH_TEST);
        gl.Disable(GL_CULL_FACE);
        gl.UseProgram(d.overlayProgram);
        d.currentProgram = d.overlayProgram;
        gl.Uniform2f(d.uViewport, static_cast<float>(d.width), static_cast<float>(d.height));
        gl.BindVertexArray(d.overlayVao);
        gl.BindBuffer(GL_ARRAY_BUFFER, d.overlayVbo);
        gl.BufferData(GL_ARRAY_BUFFER, static_cast<GLsizeiptr>(d.overlay.size() * sizeof(OverlayVertexData)), d.overlay.data(), GL_STREAM_DRAW);
        gl.ActiveTexture(GL_TEXTURE0);
        gl.Uniform1i(d.uTexture, 0);
        for (size_t i = 0; i < d.batches.size(); i++) {
            const size_t end = i + 1 < d.batches.size() ? d.batches[i + 1].first : d.overlay.size();
            if (end <= d.batches[i].first) continue;
            gl.BindTexture(GL_TEXTURE_2D, d.batches[i].texture);
            gl.DrawArrays(GL_TRIANGLES, static_cast<GLint>(d.batches[i].first), static_cast<GLsizei>(end - d.batches[i].first));
        }
        gl.BindTexture(GL_TEXTURE_2D, 0);
        gl.BindVertexArray(0);
    }

    // Resolve the samples, then copy to the window.
    gl.BindFramebuffer(GL_READ_FRAMEBUFFER, d.scene.framebuffer);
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
