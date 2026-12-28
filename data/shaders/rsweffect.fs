#version 330

uniform sampler2D s_texture;

uniform float discardValue;
uniform int comparisonFunc;
uniform int discardBlack;
uniform bool fullScreenTexture;

in vec2 texCoord;
in vec4 color;

out vec4 fragColor;

void main()
{
	vec4 result = fullScreenTexture ? vec4(1, 1, 1, 1) : texture(s_texture, texCoord);
	
	if (discardBlack == 1 && result.r == 0 && result.g == 0 && result.b == 0) {
		discard;
	}
	
	result *= color;
	
	if (comparisonFunc == 0 && result.a < discardValue) {
        discard;
    }
	
	if (comparisonFunc == 1 && result.a >= discardValue) {
        discard;
    }
	
	fragColor = result;
}
