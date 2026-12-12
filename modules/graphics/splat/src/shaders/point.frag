//=================================================================================================
// Copyright (C) 2026 GRAPE Contributors
//=================================================================================================

// Point fragment shader: opaque, flat colour. Visibility comes from the depth test.

#version 450

layout(location = 0) flat in vec4 v_color;

layout(location = 0) out vec4 out_color;

void main() {
  out_color = vec4(v_color.rgb, 1.0);
}
