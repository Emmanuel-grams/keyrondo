// A small 3D renderer for the picture of a controller: shapes are described by how far a point is from them, made into
// triangles once, and drawn by the processor. No graphics driver is needed.
#pragma once
#include <QImage>
#include <QRect>
#include <QString>
#include <cmath>
#include <functional>
#include <memory>
#include <vector>

#include "core/pad.h"

namespace P3 {
struct V2 {
    float x = 0, y = 0;
};
struct V3 {
    float x = 0, y = 0, z = 0;
    V3 operator+(const V3 &o) const { return {x + o.x, y + o.y, z + o.z}; }
    V3 operator-(const V3 &o) const { return {x - o.x, y - o.y, z - o.z}; }
    V3 operator*(float k) const { return {x * k, y * k, z * k}; }
    V3 operator*(const V3 &o) const { return {x * o.x, y * o.y, z * o.z}; }
};
inline float dot(const V3 &a, const V3 &b) { return a.x * b.x + a.y * b.y + a.z * b.z; }
inline V3 cross(const V3 &a, const V3 &b) { return {a.y * b.z - a.z * b.y, a.z * b.x - a.x * b.z, a.x * b.y - a.y * b.x}; }
inline float length(const V3 &a) { return std::sqrt(dot(a, a)); }
inline V3 unit(const V3 &a) {
    const float l = length(a);
    return l > 1e-9f ? a * (1 / l) : V3{0, 0, 1};
}
inline V3 mix(const V3 &a, const V3 &b, float t) { return a * (1 - t) + b * t; }
struct M3 {
    V3 a{1, 0, 0}, b{0, 1, 0}, c{0, 0, 1};  // rows
    V3 operator*(const V3 &v) const { return {dot(a, v), dot(b, v), dot(c, v)}; }
    M3 operator*(const M3 &o) const;
    static M3 x(float rad);
    static M3 y(float rad);
    static M3 z(float rad);
};

// how far a point is from something; less than 0 inside
using Field = std::function<float(const V3 &)>;
inline float clamp(float v, float a, float b) { return v < a ? a : v > b ? b : v; }
inline float smin(float a, float b, float k) {  // both, with a soft seam
    const float h = clamp(0.5f + 0.5f * (b - a) / k, 0, 1);
    return b * (1 - h) + a * h - k * h * (1 - h);
}
inline float smax(float a, float b, float k) { return -smin(-a, -b, k); }
float roundBox(const V3 &p, const V3 &half, float r);
float box2(float x, float y, float hx, float hy, float r);
float capsule(const V3 &p, const V3 &a, const V3 &b, float ra, float rb);
float segment2(float x, float y, V2 a, V2 b);
// Something flat with a height: rounded off at its edges.
inline float extrude(float flat, float z, float half, float r) {
    const float u = flat + r, w = std::fabs(z) - half + r;
    const float ou = u > 0 ? u : 0, ow = w > 0 ? w : 0;
    return std::fmin(std::fmax(u, w), 0.0f) + std::sqrt(ou * ou + ow * ow) - r;
}

// A closed line through points, and how far everything is from it.
class Outline {
public:
    Outline() = default;
    // the right half, from the top in the middle to the bottom in the middle
    static Outline mirrored(const std::vector<V2> &half);
    static Outline closed(const std::vector<V2> &pts);   // all around
    float at(float x, float y) const;
    V2 lo, hi;

private:
    void fill(const std::vector<V2> &pts);
    std::vector<float> m_d;
    int m_w = 0, m_h = 0;
    static constexpr float Step = 0.5f, Edge = 16;
};

struct Vertex {
    V3 p, n;
    float ao = 1;
};
struct Mesh {
    std::vector<Vertex> v;
    std::vector<quint32> i;
    V3 lo, hi;
    bool empty() const { return i.empty(); }
};
// The surface of a field within a box. shade: what takes the light away.
std::shared_ptr<Mesh> mesh(const Field &f, const V3 &lo, const V3 &hi, float cell, const Field *shade = nullptr, const V3 &at = {}, const M3 &turn = {});

struct Colours {                     // of the window
    V3 accent, seen, ink, line;      // line: what the grid is drawn with
};
struct Surface {
    V3 colour;                       // linear
    float gloss = 24, shine = 0.25f; // how small and how bright the highlight is
    float glow = 0;                  // shines by itself
};
V3 rgb(quint32 hex);                 // linear

struct Now {                         // what is pressed
    Pads::State s;
    quint32 pressed = 0, seen = 0;
    bool operator==(const Now &) const = default;
};

struct Part {
    enum Kind { Fixed, Button, Stick, Trigger, Cross } kind = Fixed;
    int bit = -1;                    // Pads::Bit; Stick: LS or RS; Cross: -1
    std::shared_ptr<Mesh> mesh;
    V3 at;                           // where its own middle is
    M3 turn;
    float travel = 0.9f;             // mm, or how far it turns
    V3 axis{0, 0, -1};               // a button goes this way when it's pressed
    std::function<Surface(const V3 &p, const V3 &n, const Now &now, const Colours &c)> paint;
    struct Label {                   // what's printed on it
        int bit = -1;
        V3 at, u{1, 0, 0}, v{0, 1, 0};
        float size = 0;              // mm high; 0: nothing
        V3 ink{1, 1, 1};
        bool lit = true;             // turns dark when it's pressed
    };
    std::vector<Label> labels;
    float reach = 0;                 // how far anything of it is from its middle, however it moves
    float grid = -1;                 // mm between two lines; 0: none; less: by its size
    V3 lo, hi;                       // of everything that moves with it
};

struct Model {
    std::vector<Part> parts;         // Fixed ones first
    V3 middle;
    float size = 100;                // how far it goes from the middle
    M3 rest;                         // how it's shown at first
    QString name;
    QString title, author, url, licence;  // whose model it is; empty: Keyrondo's own
};
void finish(Model &m);               // what's worked out from the rest
// How much of a place on a part is pressed, 0 to 1, as the grid shows it.
float pressed(const Part &p, const V3 &at, const Now &now);
// Something lights up when it's pressed; a line around what was pressed before. rim: 0 in the middle, 1 at the edge.
Surface lit(Surface s, float on, bool seen, float rim, const Colours &c);
M3 frame(const V3 &n);               // z along n
// A ready-made model, as tools/padconvert writes it. Nothing: it can't be read.
std::shared_ptr<Model> load(const QByteArray &file, QString *error = nullptr);
QString folder();                    // where they are
void setFolder(const QString &dir);
// Takes a moment; from any thread. Kept for the next time.
std::shared_ptr<const Model> model(Pads::Type t);
bool ready(Pads::Type t);
std::vector<Pads::Type> modelTypes();  // all that can be chosen
std::shared_ptr<Model> makeModel(Pads::Type t);  // Keyrondo's own shape

class Scene {
public:
    enum Look { Grid, Solid };       // lines that show its shape, or as it's really coloured
    void setModel(const std::shared_ptr<const Model> &m);
    void setLook(Look l);
    Look look() const { return m_look; }
    // fine: samples per pixel, 1 or 2; line: how wide lines are, in pixels
    void setView(const M3 &turn, const QSize &px, float zoom, int fine, float line = 1);
    void setColours(const Colours &c);
    // Draws what has changed. True: the picture is another one.
    bool update(const Now &now);
    const QImage &image() const { return m_image; }
    int partAt(const QPointF &px) const;       // -1: none
    // Where a label is on the picture: its four corners, or nothing when it can't be seen.
    bool quad(const Part &p, const Part::Label &l, float w, float h, QPolygonF *out) const;
    // Where a point of a part (in its own measures) is on the picture, in pixels. False: hidden behind something, or off the picture.
    bool spot(int part, const V3 &local, QPointF *out) const;
    const Model *model() const { return m_model.get(); }

private:
    struct Moved {
        M3 turn;
        V3 at;
    };
    Moved moved(const Part &p, const Now &now) const;
    struct Layer {
        std::vector<quint32> col, normal;
        std::vector<float> z;
        std::vector<quint8> id;
    };
    struct Corner {
        float x, y, z;
        V3 n;
    };
    struct Placed {                            // a part's corners on the picture
        std::vector<Corner> c;
        M3 turn;
        int x0 = 0, y0 = 0, x1 = -1, y1 = -1;
    };
    void place(int part, const Moved &m);
    void draw(int part, const QRect &clip, const Now &now, Layer &to) const;
    void drawInside(int part, const QRect &clip);  // the far side of it, seen from within
    float lines(const Part &p, float step, const V3 &at, const V3 &n, const V3 &seen, const M3 &turn, float mm) const;
    quint32 sample(int x, int y) const;        // with its edges
    void edges(const Now &now);                // how those are coloured
    QRect reach(const Part &p) const;          // where it can be on the picture, however it moves
    void bands(const std::vector<QRect> &rects, const std::function<void(const QRect &)> &work) const;
    void shrink(const QRect &r);
    V3 project(const V3 &model) const;         // samples, and how near
    std::shared_ptr<const Model> m_model;
    M3 m_turn;
    QSize m_px;
    int m_fine = 2, m_w = 0, m_h = 0;
    float m_focal = 1, m_dist = 520;
    Colours m_colours;
    Now m_now;
    bool m_stale = true;
    Look m_look = Grid;
    float m_line = 1;
    Layer m_back, m_front;
    std::vector<quint32> m_inside;
    std::vector<float> m_insideZ;
    std::vector<Placed> m_placed;
    std::vector<QRect> m_reach;
    std::vector<V3> m_edge;                    // of each part, linear
    std::vector<float> m_edgeOn;
    QImage m_image;
};
}  // namespace P3
