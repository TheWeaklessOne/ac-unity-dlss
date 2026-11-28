// ACU feed: exact guides for DLSS built from the game's own depth and camera.
#include "ReShade.fxh"

uniform float4 ACU_M0 < hidden = true; > = float4(1.0, 0.0, 0.0, 0.0);
uniform float4 ACU_M1 < hidden = true; > = float4(0.0, 1.0, 0.0, 0.0);
uniform float4 ACU_M2 < hidden = true; > = float4(0.0, 0.0, 1.0, 0.0);
uniform float4 ACU_M3 < hidden = true; > = float4(0.0, 0.0, 0.0, 1.0);
uniform float ACU_Mask < hidden = true; > = 0.0;
uniform float2 ACU_Jit < hidden = true; > = float2(0.0, 0.0);
uniform float ACU_Vel < hidden = true; > = 0.0;

texture DLSS5_ColorInput : COLOR;
texture AcuDepthTex : ACU_DEPTH;
texture AcuMotionTex : ACU_MOTION;
texture AcuVelTex : ACU_VEL;
sampler AcuDepthS { Texture = AcuDepthTex; AddressU = CLAMP; AddressV = CLAMP; MagFilter = POINT; MinFilter = POINT; MipFilter = POINT; };
sampler AcuMotionS { Texture = AcuMotionTex; AddressU = CLAMP; AddressV = CLAMP; MagFilter = POINT; MinFilter = POINT; MipFilter = POINT; };
sampler AcuVelS { Texture = AcuVelTex; AddressU = CLAMP; AddressV = CLAMP; MagFilter = POINT; MinFilter = POINT; MipFilter = POINT; };

texture DLSS5_MV    { Width = BUFFER_WIDTH; Height = BUFFER_HEIGHT; Format = RG16F; };
texture DLSS5_Depth { Width = BUFFER_WIDTH; Height = BUFFER_HEIGHT; Format = R32F;  };
texture DLSS5_Mask  { Width = BUFFER_WIDTH; Height = BUFFER_HEIGHT; Format = R8;    };

static const float2 ACU_Dirs[8] = { float2(1.0, 0.0), float2(-1.0, 0.0), float2(0.0, 1.0), float2(0.0, -1.0), float2(0.7, 0.7), float2(-0.7, 0.7), float2(0.7, -0.7), float2(-0.7, -0.7) };

float4 ReadVel(float2 uv) { return tex2Dlod(AcuVelS, float4(uv, 0.0, 0.0)); }
bool VelOk(float4 v, float z, float tolerance) { return v.a > 0.5 && abs(v.z - z) <= tolerance * z && abs(v.x) < 0.5 && abs(v.y) < 0.5; }
float2 VelPx(float4 v) { return float2(v.x, -v.y) * 0.5 * BUFFER_SCREEN_SIZE + ACU_Jit; }

void PS_Guides(float4 vpos : SV_Position, float2 uv : TEXCOORD, out float2 mv : SV_Target0, out float depth : SV_Target1, out float mask : SV_Target2)
{
	const float z = tex2Dlod(AcuDepthS, float4(uv, 0.0, 0.0)).r;
	const float4 p = float4(uv.x * 2.0 - 1.0, 1.0 - uv.y * 2.0, z, 1.0);
	const float4 q = float4(dot(ACU_M0, p), dot(ACU_M1, p), dot(ACU_M2, p), dot(ACU_M3, p));
	const float2 prev = q.xy / q.w;
	const float2 prev_uv = float2(prev.x * 0.5 + 0.5, 0.5 - prev.y * 0.5);
	mv = (prev_uv - uv) * BUFFER_SCREEN_SIZE;
	depth = z;
	const float flag = tex2Dlod(AcuMotionS, float4(uv, 0.0, 0.0)).a;
	if (ACU_Vel > 0.5)
	{
		const float4 vel = ReadVel(uv);
		if (VelOk(vel, z, 0.01))
			mv = VelPx(vel);
		else if (flag > 0.25)
		{
			// Skirts, hats and weapons are flagged as character but have no vertex pass: they move with their wearer.
			bool found = false;
			for (int r = 0; r < 6 && !found; ++r)
			{
				const float radius = 4.0 * (1 << r);
				for (int i = 0; i < 8 && !found; ++i)
				{
					const float4 nv = ReadVel(uv + ACU_Dirs[i] * radius * BUFFER_PIXEL_SIZE);
					if (VelOk(nv, z, 0.08)) { mv = VelPx(nv); found = true; }
				}
			}
		}
	}
	mask = flag > 0.25 ? ACU_Mask : 0.0;
}

technique DLSS5_Feed
{
	pass Guides
	{
		VertexShader = PostProcessVS;
		PixelShader = PS_Guides;
		RenderTarget0 = DLSS5_MV;
		RenderTarget1 = DLSS5_Depth;
		RenderTarget2 = DLSS5_Mask;
	}
}
