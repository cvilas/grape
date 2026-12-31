//=================================================================================================
// Copyright (C) 2026 GRAPE Contributors
//=================================================================================================

// Point vertex shader: draws each point of a point cloud as one opaque pixel.
//
// Runs once per point, drawn as a point list; the vertex index selects the point. Points are
// opaque and depth tested, so they need no sorting and hidden points cost little. One pixel per
// point keeps the cost low where many points overlap, e.g. when a whole large cloud is in view.
//
// Depth is 'reversed': NEAR / depth, which is 1 at the near plane and falls towards 0 with
// distance. Stored as a float, this keeps precision at all distances without a far plane.
//
// Resource bindings follow SDL GPU conventions for SPIR-V vertex shaders:
// set 0: storage buffers, set 1: uniform buffers

#version 450

// One point. Layout must match GpuPoint in renderer.cpp
struct GpuPoint {
  vec3 position;  // world frame
  uint rgba;      // packed RGBA8, R in least significant byte
};

layout(std430, set = 0, binding = 0) readonly buffer PointBuffer {
  GpuPoint points[];
};

layout(std140, set = 1, binding = 0) uniform CameraUniforms {
  mat4 view;      // world to camera. Camera looks along -Z, +Y up, +X right
  vec2 focal;     // focal length (pixels)
  vec2 viewport;  // viewport size (pixels)
};

layout(location = 0) flat out vec4 v_color;

const float NEAR = 0.01;  // near clip distance (m)

// A vertex position that the GPU will clip
const vec4 CULLED = vec4(0.0, 0.0, 2.0, 1.0);

void main() {
  const GpuPoint p = points[gl_VertexIndex];
  const vec3 t = (view * vec4(p.position, 1.0)).xyz;
  const float depth = -t.z;
  if (depth < NEAR) {
    gl_Position = CULLED;
    return;
  }
  const vec2 half_viewport = 0.5 * viewport;
  const vec2 center_px = focal * t.xy / depth;
  gl_PointSize = 1.0;  // SDL requires it for point lists
  gl_Position = vec4(center_px / half_viewport, NEAR / depth, 1.0);
  v_color = unpackUnorm4x8(p.rgba);
}
