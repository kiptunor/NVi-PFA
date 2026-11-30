#version 450

layout(location = 0) out vec4 outColor;

struct GridLine
{
    float pos;
    float pad0;
    float pad1;
    float pad2;
};

layout(std430, set = 0, binding = 0) readonly buffer GridLineBuf
{
    GridLine lines[];
};

layout(std140, set = 1, binding = 0) uniform GridUniforms
{
    float winW;
    float winH;
    float lineWidth;
    float verticalCount;
    vec4 dark;
    vec4 veryDark;
} u;

// Mirrors SDLRenderer::DrawRect's index order:
//   indices = { 0, 1, 2, 2, 3, 0 }
//   0 = TL, 1 = TR, 2 = BR, 3 = BL
vec2 quadVert(int vid) {
    if (vid == 0 || vid == 5) return vec2(0.0, 0.0); // TL
    if (vid == 1) return vec2(1.0, 0.0);             // TR
    if (vid == 2 || vid == 3) return vec2(1.0, 1.0); // BR
    return vec2(0.0, 1.0);                           // BL (vid == 4)
}

// vertical:   c1=dark, c2=veryDark, c3=veryDark, c4=dark
// horizontal: c1=dark, c2=dark,     c3=veryDark, c4=veryDark
vec4 cornerColor(int vid, bool vertical) {
    if (vertical)
        return (vid == 0 || vid == 4 || vid == 5) ? u.dark : u.veryDark;
    return (vid == 0 || vid == 1 || vid == 5) ? u.dark : u.veryDark;
}

void BgGridVS()
{
    int vid       = gl_VertexIndex % 6;
    uint iid      = uint(gl_InstanceIndex);
    bool vertical = iid < uint(u.verticalCount);
    GridLine line = lines[iid];

    vec2 q = quadVert(vid);

    // line.pos is the left/top edge, so a 3px line covers [pos, pos + 3).
    vec2 pos;
    if(vertical)
        pos = vec2(line.pos + q.x * u.lineWidth, q.y * u.winH);
    else
        pos = vec2(q.x * u.winW, line.pos + q.y * u.lineWidth);

    float ndcX  = (pos.x / u.winW) * 2.0 - 1.0;
    float ndcY  = 1.0 - (pos.y / u.winH) * 2.0;
    gl_Position = vec4(ndcX, ndcY, 0.0, 1.0);
    outColor    = cornerColor(vid, vertical);
}