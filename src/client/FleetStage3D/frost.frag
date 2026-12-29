#version 440
layout(location=0) in vec2 qt_TexCoord0;
layout(location=0) out vec4 fragColor;
layout(std140,binding=0) uniform buf {
    mat4 qt_Matrix; float qt_Opacity; vec2 axis;
} u;
layout(binding=1) uniform sampler2D source;

// Separable Gaussian, sigma = 2.7 grid cells, normalised over +/- 8 cells.
// On the 2:1 reduction each tap integrates four input texels; the second
// pass reads the result at its native resolution. No unfiltered centre tap.
void main() {
    const float w[9] = float[9](.147984995,.138175384,.112478541,
                                .079824217,.049388480,.026640517,
                                .012528112,.005136350,.001835902);
    vec4 sum=texture(source,qt_TexCoord0)*w[0];
    for (int i=1;i<=8;++i) {
        vec2 offset=float(i)*u.axis;
        sum+=(texture(source,qt_TexCoord0+offset)+texture(source,qt_TexCoord0-offset))*w[i];
    }
    fragColor=sum*u.qt_Opacity;
}
