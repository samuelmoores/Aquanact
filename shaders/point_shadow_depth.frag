#version 330 core

in vec3 FragWorldPos;
in vec2 TexCoord;

uniform vec3 lightPosition;
uniform float farPlane;
uniform sampler2D baseTexture;
uniform bool hasBaseTexture;
uniform float materialOpacity;

void main()
{
    float textureAlpha = hasBaseTexture ? texture(baseTexture, TexCoord).a : 1.0;
    if (textureAlpha * materialOpacity < 0.5)
        discard;
    gl_FragDepth = length(FragWorldPos - lightPosition) / farPlane;
}
