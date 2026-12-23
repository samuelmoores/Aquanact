#version 330 core

in vec2 TexCoord;
uniform sampler2D baseTexture;
uniform bool hasBaseTexture;
uniform float materialOpacity;

void main()
{
    float textureAlpha = hasBaseTexture ? texture(baseTexture, TexCoord).a : 1.0;
    if (textureAlpha * materialOpacity < 0.5)
        discard;
}
