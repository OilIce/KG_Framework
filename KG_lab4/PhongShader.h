#pragma once

inline constexpr char PhongShaderSource[] = R"HLSL(
cbuffer SceneConstants : register(b0)
{
    row_major float4x4 gWorldViewProjection;
    row_major float4x4 gWorld;
    float4 gLightDirection;
    float4 gLightColor;
    float4 gAmbientColor;
    float4 gCameraPosition;
    float4 gMaterialColor;
};

struct VertexInput
{
    float3 Position : POSITION;
    float3 Normal : NORMAL;
};

struct PixelInput
{
    float4 Position : SV_POSITION;
    float3 WorldPosition : TEXCOORD0;
    float3 Normal : TEXCOORD1;
};

PixelInput VSMain(VertexInput input)
{
    PixelInput output;

    float4 localPosition = float4(input.Position, 1.0f);
    float4 worldPosition = mul(localPosition, gWorld);

    output.Position = mul(localPosition, gWorldViewProjection);
    output.WorldPosition = worldPosition.xyz;
    output.Normal = normalize(mul(float4(input.Normal, 0.0f), gWorld).xyz);

    return output;
}

float4 PSMain(PixelInput input) : SV_TARGET
{
    float3 normal = normalize(input.Normal);
    float3 lightDirection = normalize(-gLightDirection.xyz);
    float3 viewDirection = normalize(gCameraPosition.xyz - input.WorldPosition);
    float3 reflectionDirection = reflect(-lightDirection, normal);

    float diffuseAmount = saturate(dot(normal, lightDirection));
    float specularAmount = 0.0f;

    if (diffuseAmount > 0.0f)
    {
        specularAmount = pow(
            saturate(dot(reflectionDirection, viewDirection)), 40.0f);
    }

    float3 ambient = gAmbientColor.rgb * gMaterialColor.rgb;
    float3 diffuse = gLightColor.rgb * gMaterialColor.rgb * diffuseAmount;
    float3 specular = gLightColor.rgb * 0.35f * specularAmount;

    float3 finalColor = saturate(ambient + diffuse + specular);
    return float4(finalColor, gMaterialColor.a);
}
)HLSL";
