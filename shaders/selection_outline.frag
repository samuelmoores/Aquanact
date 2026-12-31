#version 330 core

uniform vec4 outlineColor;
uniform sampler2D baseTexture;
uniform bool hasBaseTexture;
uniform float materialAlpha;

in vec2 texCoord;
layout (location = 0) out vec4 FragColor;

void main()
{
	if (materialAlpha <= 0.0 || (hasBaseTexture && texture(baseTexture, texCoord).a <= 0.0))
		discard;
	FragColor = outlineColor;
}
