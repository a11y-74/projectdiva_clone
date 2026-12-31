#pragma once
#include "Types.h"
#include "Graphics/Auth3D/ObjSet.h"
#include <functional>
#include <memory>
#include <string>
#include <unordered_map>
#include <unordered_set>
#include <vector>

namespace Comfy::Diva3D
{
	struct StageParticles
	{
		std::string texture;
		int count=0, farCount=0;
		vec4 color=vec4(1);
		vec3 velocity{}, variation{}, extent{}, offset{}, farExtent{}, farOffset{};
		vec2 size=vec2(0.012f);
		float ring=16, density=1, bias=0;
	};

	struct A3DCFile;

	struct SceneLighting
	{
		void ApplyLightControls(const A3DCFile& anim, f32 frame);
		vec4 charaColor0 = vec4(0), charaColor1 = vec4(1, 1, 1, 0);
		vec3 charaLightDir = glm::normalize(vec3(0.45f, 0.72f, 0.55f));
		vec3 charaDiffuse = vec3(1.05f, 1.02f, 1.00f);
		vec3 charaAmbient = vec3(0.42f, 0.44f, 0.50f);
		vec3 charaSpecular = vec3(0.95f, 0.96f, 1.00f);

		vec3 stageLightDir = glm::normalize(vec3(0.35f, 0.80f, 0.45f));
		vec3 stageDiffuse = vec3(1.05f, 1.04f, 1.02f);
		vec3 stageAmbient = vec3(0.38f, 0.40f, 0.48f);
		vec3 stageSpecular = vec3(0.85f, 0.88f, 0.95f);

		vec4 focus=vec4(0), grade=vec4(2,2,2,0);
		bool drawFallbackSky = true;
		vec3 skyZenith = vec3(0.30f, 0.58f, 0.92f);
		vec3 skyHorizon = vec3(0.75f, 0.88f, 0.98f);
		vec3 groundBounce = vec3(0.24f, 0.22f, 0.30f);

		f32 exposure = 1.08f;
		f32 nprExposure = 2.0f;
		i32 toneMethod = -1;
		bool autoExposure = false;
		i32 frameTick = 0, fieldId = 0;
		f32 toneGamma = 1.0f;
		f32 saturation = 1.0f;
		i32 saturationPower = 1;
		vec4 fadeColor=vec4(0);
		i32 fadeMode=0;
		vec3 toneMin = vec3(0), toneMax = vec3(1);
		vec3 bloomSigma = vec3(1.5f);
		vec3 bloomGain = vec3(1.0f);
		f32 bloomIntensity = 0.28f;
		StageParticles fogRing, rain, snow;
		f32 bumpFogDensity=0, bumpFogStart=20, bumpFogEnd=1000;
		f32 fogDensity = 0.0f;
		f32 fogStart = 40.0f;
		f32 fogEnd = 220.0f;
		vec3 fogColor = vec3(0.0f);
		f32 fogHeightDensity = 0.0f;
		f32 fogHeightStart = 0.0f;
		f32 fogHeightEnd = 10.0f;
		vec3 fogHeightColor = vec3(1.0f);
		f32 faceOffset = 0.0f;
		f32 faceScale = 0.0f;
		bool toneCurveEnabled = false;
		vec3 toneCurveDir = vec3(0.0f, 1.0f, 0.0f);
		vec3 toneCurveAmbient = vec3(0.0f);
		vec3 toneCurveDiffuse = vec3(0.0f);
		vec4 toneCurveParam = vec4(0.0f);
		bool useToonProbe = false;
		i32 nprType = 0; // 0 = Future Tone PBR/Blinn, 1 = Future Tone NPR/Toon (pv_field npr_type=1)
	};

	struct GpuObj;
	struct ObjMaterialOverride
	{
		std::unordered_map<std::string, mat4> uvByTexName; // lowercase texture name -> extra UV transform
		std::unordered_map<std::string, u32> texSwapByName; // lowercase base texture name -> replacement GLuint
		const GpuObj* morphTarget=nullptr;
		float morphWeight=0;
		u32 morphVbo=0;
		bool Empty() const { return !morphTarget && uvByTexName.empty() && texSwapByName.empty(); }
	};

	struct CameraState
	{
		vec3 eye = vec3(0.0f, 1.45f, 3.2f);
		vec3 target = vec3(0.0f, 1.05f, 0.0f);
		vec3 up = vec3(0.0f, 1.0f, 0.0f);
		f32 verticalFovRad = glm::radians(38.0f);
		f32 nearPlane = 0.05f;
		f32 farPlane = 2000.0f;
	};

	struct GpuSubMesh
	{
		u32 materialIndex = 0;
		u32 ebo = 0;
		u32 indexCount = 0;
		u32 glIndexType = 0;
		u32 glPrimitive = 0;
		bool transparent = false;
		bool hasSkinning = false;
		std::vector<u16> boneIndices;
		vec3 center = vec3(0.0f);
		f32 radius = 0.0f;
	};

	struct GpuMesh
	{
		u32 vao = 0;
		u32 vaoPrimaryUv = 0;
		u32 vbo = 0;
		std::string name;
		bool hasSkinning = false;
		bool hasSeparateUv1 = false;
		bool hasVertexColor = false;
		bool hasHdrVertexColor = false;
		bool hasVertexAlpha = false;
		mutable bool vaoColorEnabled = true;
		mutable bool vaoPrimaryColorEnabled = true;
		size_t vertexCount=0;
		bool boneIndicesDiv3 = false;
		std::vector<GpuSubMesh> subMeshes;
	};

	struct GpuMaterial
	{
		std::string name;
		std::string shaderType;
		std::string maskTexName;
		std::string diffuseTexName; // lowercase texture name from tex_db for tex_transform / tex_pat
		u32 diffuseTexId = 0;       // original TexID
		i32 anisoDirection = 0;
		i32 shaderMode = 0; // 0=Stage/Blinn, 1=Skin, 2=Hair, 3=Cloth, 4=Sky, 5=Eye, 6=Water, 7=Item, 8=Constant, 9=Lambert, 10=Silhouette, 11=Tights, 12=Simple, 13=Water02, 14=Sun, 15=Star, 16=Floor, 17=Fence
		u32 diffuseTex = 0;
		u32 maskTex = 0;
		u32 normalTex = 0;
		u32 specularTex = 0;
		u32 translucencyTex = 0;
		u32 translucencyUvIndex = 0;
		mat4 translucencyMatrix = mat4(1);
		u32 transparencyTex = 0;
		u32 envCubeTex = 0;
		bool normalIsBC5 = false;
		u32 maskBlendMode = 0;
		u32 maskUvIndex = 1;
		u32 transparencyUvIndex = 0;
		bool doubleSided = false;
		bool punchThrough = false;
		bool forceOpaque = false;
		bool transparent = false;
		u32 blendSrc = 0x0302, blendDst = 0x0303; // GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA
		bool noFog = false, constantLighting = false;
		bool heightFog = false, mappedFog = false;
		bool useVertexColor = false;
		bool noRendering = false;
		bool isStageCard = false;
		bool isLiveStageTv = false;
		vec4 diffuseColor = vec4(1.0f);
		vec4 ambientColor = vec4(1.0f);
		vec4 specularColor = vec4(0.5f);
		vec4 emissionColor = vec4(0.0f);
		f32 shininess = 32.0f;
		f32 fresnel = 7.f, lineLight = 0.f;
		f32 reflectivity = 0.0f;
		f32 bumpDepth = 1.0f;
		mat4 uvMat0 = mat4(1.0f);
		mat4 uvMat1 = mat4(1.0f);
	};

	struct GpuObj
	{
		std::string name;
		std::string lowerName;
		bool isSkinned = false;
		bool isEffectObj = false;
		std::vector<GpuMesh> meshes;
		std::vector<GpuMaterial> materials;
	};

	struct ModuleTone
	{
		vec3 blend{1.f}, offset{0.f};
		float hue=0, saturation=1, value=0, contrast=1;
		bool inverse=false, enabled=true;
	};
	using ModuleTones = std::unordered_map<std::string, ModuleTone>;

	struct GpuObjSet
	{
		std::string name;
		std::vector<GpuObj> objects;
		std::unordered_map<u32, u32> texById; // TexID -> GLuint
		std::vector<u32> ownedTextures;
	};

	class Diva3DRenderer
	{
	public:
		Diva3DRenderer() = default;
		~Diva3DRenderer();

		void SetShaderCacheDirectory(const std::string& directory);
		void SetTextureCacheDirectory(const std::string& directory);
		// Precompiles core Future Tone material shaders into the on-device binary shader cache.
		int PrecompileCoreShaders(const std::function<void(int done, int total)>& progress = nullptr);
		// Precompiles every FT material shader variant referenced by an uploaded ObjSet.
		void PrecompileObjSetMaterials(const GpuObjSet& gpuSet, bool isCharacter);
		// 0 = Fast (mobile/low-end iGPU), 1 = Balanced (720p cap, half-res SSS, no MLAA), 2 = High (full native + MLAA)
		void SetAntiAliasing(i32 mode);
        void SetQuality(i32 quality, i32 renderHeight = -1);
		void SetTextureQuality(i32 texQuality);
		i32 Quality() const { return qualityLevel; }
		i32 TextureQuality() const { return textureQualityLevel; }
        bool InitGL(i32 width, i32 height);
		void Resize(i32 width, i32 height);
		void DestroyGL();
		void ApplyIblDirections(SceneLighting& light,bool chara=true,bool stage=true) const {
			if (!hasIblDiffCoef) return;
			if (chara) light.charaLightDir=iblLitDir[0];
			if (stage) light.stageLightDir=iblLitDir[1];
		}
		bool LoadIbl(const std::vector<u8>& bytes);
		bool PreloadIbl(const std::string& key, const std::vector<u8>& bytes);
		bool BindCachedIbl(const std::string& key);
		void SetToonProbe(const std::string& key);
		void ClearIblCache();

		std::shared_ptr<GpuObjSet> UploadObjSet(const Comfy::Graphics::ObjSet& objSet, bool isCharacter, const ModuleTones* tones=nullptr);
		void FreeObjSet(GpuObjSet& gpuSet);
		void RegisterTexDb(const u8* data, size_t size);
		u32 FindGlTexByName(const std::string& lowerName) const;

		void BeginFrame(const CameraState& camera, const SceneLighting& lighting, bool transparentBg = false);
		void DrawBackgroundTexture(u32 glTex, bool flipY = true);
		void SetFrameTextures(const std::vector<std::string>& lowerNames)
		{
			frameTextureNames.clear();
			for (const auto& n : lowerNames)
				if (!n.empty()) frameTextureNames.insert(n);
			frameTexValid = false;
		}
		void ClearFrameTextures() { frameTextureNames.clear(); frameTexValid = false; activeFrameTex = 0; }
		void SetLiveStageTexIds(const std::unordered_set<u32>& ids) { liveStageTexIds = ids; }
		void SetCacheOutput(bool enable) { cacheOutputRequested = enable; }
		bool HasCachedOutput() const { return bgCacheTex != 0 && bgCacheValid; }
		void PresentCachedOutput(bool alphaBlend = false);
		void DrawObjSet(
			const GpuObjSet& gpuSet,
			const mat4& worldMatrix,
			bool isCharacter,
			const std::unordered_map<std::string, mat4>* perObjTransforms = nullptr,
			const std::unordered_map<std::string, bool>* perObjVisibility = nullptr,
			const std::vector<std::vector<mat4>>* perObjSkinPalettes = nullptr);
		void DrawSingleObj(
			const GpuObj& obj,
			const mat4& worldMatrix,
			bool isCharacter,
			const std::vector<mat4>* skinPalette = nullptr,
			const ObjMaterialOverride* matOverride = nullptr);
		void IncludeExposureHead(const mat4& head) { exposureHeads.push_back(head); }
		void SetPerformerColorEnabled(bool enabled) { performerColorEnabled = enabled; }
		void IncludeShadowCenter(vec3 center) { shadowCenters.push_back(center); }
		void EndFrame();

		bool CaptureRGBA(std::vector<u8>& outRgba, i32& outW, i32& outH) const;

		i32 Width() const { return fbWidth; }
		i32 Height() const { return fbHeight; }
		i32 LastDrawCount() const { return lastFrameDrawCount; }
		static i32 GetProcessMemoryMB();
		const std::string& GlVersion() const { return glVersionStr; }
		const std::string& GlRenderer() const { return glRendererStr; }
		const std::string& LastError() const { return lastError; }

	private:
		struct FrameTransform
		{
			mat4 world = mat4(1.0f);
			mat4 worldInv = mat4(1.0f);
			mat4 worldView = mat4(1.0f);
			mat4 worldViewInv = mat4(1.0f);
			bool negDet = false;
		};

		struct TransparentDraw
		{
			const GpuObj* obj = nullptr;
			const GpuMesh* mesh = nullptr;
			const GpuSubMesh* sub = nullptr;
			const GpuMaterial* mat = nullptr;
			i32 transformIdx = -1;
			i32 skinPaletteIdx = -1;
			i32 matOverrideIdx = -1;
			u32 morphVbo = 0;
			bool isCharacter = false;
			bool performerColor = true;
			f32 distSq = 0.0f;
			// Pre-packed per-frame UBO offsets (eliminates all mid-pass glBufferSubData stalls!)
			u32 jointOffset = 0xFFFFFFFFu;
			u32 jointCount = 0;
			u32 batchOffset = 0xFFFFFFFFu;
			u32 flagsOffset = 0xFFFFFFFFu;
			u32 resolvedProg = 0;
			u32 sssBatchOffset = 0xFFFFFFFFu;
			u32 sssFlagsOffset = 0xFFFFFFFFu;
			u32 sssProg = 0;
			u32 effDiffTex = 0;
			u32 effMaskTex = 0;
			bool hasPrepackedTex = false;
		};

		struct MainLocs
		{
			i32 u_World = -1, u_ViewProj = -1, u_UVMat0 = -1, u_UVMat1 = -1;
			i32 u_UseSkinning = -1, u_JointCount = -1;
			i32 u_HasDiffuse = -1, u_HasMask = -1, u_HasNormal = -1, u_HasSpecular = -1, u_HasTrans = -1;
			i32 u_HasEnvironment = -1, u_HasShadow = -1, u_HasIbl = -1;
			i32 u_ShadowPass = -1, u_ContourView = -1, u_ShadowVP = -1;
			i32 u_NormalIsBC5 = -1, u_AnisoDirection = -1, u_ShaderMode = -1, u_PunchThrough = -1;
			i32 u_UseVertexColor = -1, u_NoFog = -1, u_HeightFog = -1, u_HeightColor = -1;
			i32 u_MaskBlendMode = -1, u_MaskUvIndex = -1;
			i32 u_DiffuseColor = -1, u_AmbientColor = -1, u_SpecularColor = -1, u_EmissionColor = -1;
			i32 u_Shininess = -1, u_Reflectivity = -1, u_BumpDepth = -1;
			i32 u_CameraPos = -1, u_LightDir = -1, u_LightDiffuse = -1, u_LightAmbient = -1, u_LightSpecular = -1;
			i32 u_SkyZenith = -1, u_SkyHorizon = -1, u_GroundBounce = -1;
			i32 u_FogDensity = -1, u_FogStart = -1, u_FogEnd = -1, u_FogColor = -1;
			i32 u_NprType = -1, u_Character = -1;
		};

		struct WeatherLocs
		{
			i32 view = -1, proj = -1, mode = -1, volume = -1, base = -1, velocity = -1;
			i32 variation = -1, params = -1, color = -1, sprite = -1, textured = -1;
		};

		struct FocusLocs
		{
			i32 sceneTex = -1, depthTex = -1, camera = -1, focus = -1, grade = -1;
		};

		struct SkyBgLocs
		{
			i32 u_SkyZenith = -1, u_SkyHorizon = -1, u_GroundBounce = -1;
		};

		struct BloomBrightLocs
		{
			i32 u_SceneTex = -1;
		};

		struct BloomBlurLocs
		{
			i32 u_SrcTex = -1, u_Direction = -1, u_Gaussian = -1;
		};

		struct ExposureLocs
		{
			i32 u_Luma = -1, u_Previous = -1, u_Advance = -1, u_Spot = -1;
		};

		struct TonemapLocs
		{
			i32 u_SceneTex = -1, u_BloomTex = -1, u_ExposureHistory = -1, u_AutoExposure = -1;
			i32 u_NprType = -1, u_Exposure = -1, u_ToneMethod = -1, u_SaturationPower = -1;
			i32 u_ToneGamma = -1, u_Saturation = -1, u_Fade = -1, u_FadeMode = -1;
			i32 u_ToneMin = -1, u_ToneMax = -1, u_BloomIntensity = -1, u_BloomGain = -1;
			i32 u_TransparentBg = -1;
		};

		bool CreateShaders();
		u32 ResolveFtMaterialProgram(u32 modeId, bool doSkin, bool punchThrough, bool morphing);
		bool CreateFramebuffers(i32 w, i32 h);
		void DestroyFramebuffers();
		void ComputeOutputViewport(i32& vx, i32& vy, i32& vw, i32& vh) const;
		bool NeedsCoverCrop() const;
		vec4 ComputeCoverUvRect() const;
		bool EnsureBgCacheFbo();
		i32 PushFrameTransform(const mat4& world);
		i32 PushFrameSkinPalette(const std::vector<mat4>& palette);
		i32 PushFrameMatOverride(const ObjMaterialOverride& ov);
		void ResetFrameStateCache();
		void BindFtPassTextures(const u32* cubes);
		void UploadRingUbo(u32 buf, size_t& cursor, size_t cap, int slot, const void* data, size_t bytes);
		void FtBlock(int slot, const vec4* values, size_t count);
		void InvalidateColor0() const;
		void InvalidateDepthStencil() const;
		void PrepareFrameUbos(bool willHaveShadows, bool willHaveSss);
		bool IsSphereInFrustum(const vec3& worldCenter, f32 worldRadius) const;
		void DrawSubMeshImmediate(
			const GpuMesh& mesh,
			const GpuSubMesh& sub,
			const GpuMaterial& mat,
			const FrameTransform& xf,
			bool isCharacter,
			i32 skinPaletteIdx,
			const ObjMaterialOverride* matOverride = nullptr,
			u32 morphVbo = 0,
			const TransparentDraw* prepacked = nullptr);
		u32 UploadTexture(const Comfy::Graphics::Tex& tex, bool& outIsBC5, bool isCharacter = false, const ModuleTone* tone=nullptr);

		i32 fbWidth = 1280;
		i32 fbHeight = 720;
		i32 antiAliasing=0;
        i32 fxaaLoc=-1;
        i32 qualityLevel = 1; // Crisp Balanced default (900p 3D PV + native Retina 2D HUD)
		i32 textureQualityLevel = 1; // 0=Low(512), 1=Medium(1024), 2=High(2048), 3=Max(4096)
		bool initialized = false;
		bool framebuffersDirty = false;
		bool toonTargets = false;
		bool hasS3TC = false;
		bool hasRGTC = false;
		bool hasBPTC = false;
		bool hasColorBufferFloat = false;
		bool hasColorBufferHalfFloat = false;
		bool hasFloatLinear = false;
		bool hasProgramBinary = false;
		f32 maxAnisotropy = 1.0f;
		u32 hdrInternalFmt = 0x881A; // GL_RGBA16F (falls back to GL_RGBA8 on ES 3.0 without half-float FBO)
		u32 hdrPixelType = 0x140B;   // GL_HALF_FLOAT (or GL_UNSIGNED_BYTE)
		int outputFramebuffer = 0;
        int outputWidth = 0, outputHeight = 0;
		i32 requestedHeight = -1; // -1 follows quality, 0 follows the window, positive fixes 3D height.
        std::string glVersionStr;
		std::string glRendererStr;

		u32 weatherProgram=0, fogMapFbo=0, fogMapTex=0;
		bool fogMapReady=false;
		void DrawWeather(const StageParticles& particles, int mode);
		void PrepareFogMap();
		static constexpr int kRingSlots = 3;
		int ringSlot = 0;
		u32 jointRing[kRingSlots] = {};
		u32 ftBatchRing[kRingSlots] = {};
		u32 ftQuadRing[kRingSlots] = {};
		u32 ftPostRing[kRingSlots] = {};
		u32 ftSceneRing[kRingSlots] = {};
		size_t jointSlotCap[kRingSlots] = {};
		size_t batchSlotCap[kRingSlots] = {};
		size_t flagsSlotCap[kRingSlots] = {};
		struct PackedSkinEntry { u32 offset; u32 count; };
		std::unordered_map<uint64_t, PackedSkinEntry> scratchPackedSkins;
		size_t ftPostCap = 65536;
		size_t ftSceneCap = 65536;
		size_t ftPostCursor = 0;
		size_t ftSceneCursor = 0;
		std::vector<u8> cpuJointStaging;
		std::vector<u8> cpuBatchStaging;
		std::vector<u8> cpuFlagsStaging;
		vec4 frustumPlanes[6] = {};
		i32 identityXfIdx = -1;
		u32 mainProgram = 0;
		u32 jointBuffer = 0;
		u32 uboAlign = 256;
		u32 ssboAlign = 256;
		size_t ftQuadStride = 256;
		size_t ftBatchStride = 768;
		size_t jointStride = 256 * 3 * sizeof(vec4);
		size_t ftQuadRingCap = 0;
		size_t ftBatchRingCap = 0;
		size_t jointRingCap = 0;
		size_t ftQuadRingCursor = 0;
		size_t ftBatchRingCursor = 0;
		size_t jointRingCursor = 0;
		size_t lastJointRingOffset = 0;
		bool lastJointRingValid = false;
		u32 skyBgProgram = 0;
		u32 bgVideoProgram = 0;
		i32 bgVideoFlipLoc = -1;
		i32 bgVideoOpaqueLoc = -1;
		i32 bgVideoUvRectLoc = -1;
		u32 bgCacheFbo = 0;
		u32 bgCacheTex = 0;
		bool cacheOutputRequested = false;
		bool bgCacheValid = false;
		float shadowDepthSpan = 5.39f;
		u32 bloomBrightProgram = 0;
		u32 bloomBlurProgram = 0;
		u32 tonemapProgram = 0;
        u32 ftEye = 0, ftBatch = 0, ftMin = 0, ftMinNpr = 0, ftScatter = 0;
        u32 skinFbo = 0, skinDepth = 0, skinTex = 0;
        u32 skinHalfFbo = 0, skinHalfDepth = 0, skinHalfTex = 0;
        bool skinPass = false, skinReady = false;
        u32 scatterFbo[2] = {}, scatterTex[2] = {};
        f32 skinStrength = 0.0f;
		std::unordered_map<std::string,u32> ftMaterials;
		std::unordered_map<u32, u32> ftMaterialCache;
		MainLocs mainLocs {};
		WeatherLocs weatherLocs {};
		FocusLocs focusLocs {};
		SkyBgLocs skyBgLocs {};
		BloomBrightLocs bloomBrightLocs {};
		BloomBlurLocs bloomBlurLocs {};
		ExposureLocs exposureLocs {};
		TonemapLocs tonemapLocs {};
		bool envTraceScene = false;
		bool envTraceTextures = false;
		bool envValidateFt = false;
		bool envRawShadow = false;
		bool envDisableContour = false;
		bool envDisableMlaa = false;

		vec3 curCamFwd = vec3(0.0f, 0.0f, -1.0f);
		u32 boundProgram = 0;
		u32 boundVao = 0;
		bool needsConstantColor = true;
		u32 boundEbo = 0;
		i32 primRestartState = -1;
		u32 lastPrimRestartIdx = 0;
		size_t boundJointOffset = SIZE_MAX;
		bool eyeOpticsBound = false;
		bool mainPassHeaderUploaded = false;
		i32 mainLastHasDiffuse = -1;
		i32 mainLastHasMask = -1;
		i32 mainLastHasTrans = -1;
		i32 lastFrameDrawCount = 0;
		i32 cullState = -1;
		i32 lastFtSceneKey = -1;
		vec3 lastFtSceneEmiss = vec3(-1.0f);
		i32 lastUploadedSkinPaletteIdx = -1;
		const GpuSubMesh* lastUploadedSkinSub = nullptr;
		bool ftPassTexturesBound = false;
		bool mainProgramPerFrameReady = false;
		bool mainProgramLastIsChar = false;
		u32 lastBoundTex2D[21] = {};
		u32 lastBoundTexCube[14] = {};
        u32 ftQuad = 0, ftParams = 0, ftExtract = 0, ftGaussian = 0, ftNpr = 0, ftYcc = 0, ftLinear = 0, ftLinear2 = 0;
        u32 toneMapLutTex = 0;
        f32 lastLutGamma = -1.0f;
        f32 lastLutSat = -1.0f;
        i32 lastLutSatPow = -1;
		u32 quadVao = 0;
		u32 whiteTex = 0, blackTex = 0;
		u32 flatNormalTex = 0;
		u32 iblTextures[5] = {};
		vec3 iblLitDir[4] = { vec3(0.0f, 1.0f, 0.0f), vec3(0.0f, 1.0f, 0.0f), vec3(0.0f, -1.0f, 0.0f), vec3(0.0f, 1.0f, 0.0f) };
		vec3 iblLitCol[4] = { vec3(0.5f), vec3(0.5f), vec3(0.15f), vec3(0.0f) };
		mat4 iblDiffCoef[2][3] = {};
		bool hasIblDiffCoef = false;
		bool iblTexturesOwnedByCache = false;
		struct CachedIblSet {
			u32 textures[5] = {};
			vec3 litDir[4] = {};
			vec3 litCol[4] = {};
			mat4 diffCoef[2][3] = {};
			bool hasDiffCoef = false;
		};
		std::unordered_map<std::string, CachedIblSet> cachedIblSets;
		const CachedIblSet* toonProbe = nullptr;
		void UpdateToneMapLut();

		i32 activeShadowSize = 768;
		bool contourPass=false;
		u32 ftContour=0,ftContourNpr=0,contourDepth=0;
		u32 ftEdge=0,ftArea=0,ftBlend=0,aaTable=0,aaTex=0,aaFbo=0;
		void DrawMlaa();
		u32 ftEsmGauss=0,ftEsmMin=0,ftEsmErode=0;
		u32 esmFbo[4]={},esmTex[4]={};
		bool esmReady=false;
		void FilterShadowDepth();
		u32 shadowFbo = 0, shadowDepth = 0;
		mat4 shadowVP = mat4(1);
		bool shadowPass = false, shadowsReady = false;
		std::vector<vec3> shadowCenters;
		std::vector<TransparentDraw> stageOpaque;
		std::vector<TransparentDraw> characterOpaque;
		std::vector<FrameTransform> frameTransforms;
		size_t frameTransformCount = 0;
		std::vector<std::vector<mat4>> frameSkinPalettes;
		std::vector<std::vector<vec4>> frameSkinRows;
		size_t frameSkinPaletteCount = 0;
		std::vector<ObjMaterialOverride> frameMatOverrides;
		size_t frameMatOverrideCount = 0;
		void DrawCharacterShadows();
		u32 hdrFbo = 0;
		u32 hdrColorOnlyFbo = 0;
		u32 hdrColorTex = 0;
		u32 hdrDepthTex = 0, focusProgram = 0;
		std::vector<mat4> exposureHeads;
		u32 ftReduce=0, ftMinify=0, ftMeasure=0, ftAverage=0, ftCone=0, ftComposite=0;
		u32 meterFbo[7]={}, meterTex[7]={}, historyFbo=0, historyTex=0;
		u32 meterScratchFbo[4]={}, meterScratchTex[4]={};
		int historyPos=0;
		void FtPostProcess(u32 source, bool adapt);
		u32 exposureProgram = 0;
		u32 exposureFbo[2] = {}, exposureTex[2] = {};
		i32 exposureIndex = 0, exposureTick = -1, exposureField = -1;
		u32 bloomFbo[2] = {};
		u32 bloomTex[2] = {};
		i32 bloomW = 0;
		i32 bloomH = 0;

		std::unordered_map<u32, u32> globalTexById;
		std::unordered_map<u32, bool> globalTexIsBC5;
		std::unordered_map<u32,u32> skyPlaneTypes;
		std::unordered_map<u32,u32> skippedMips;
		float OriginalLodBias(u32 tex) const {
			const auto it = skippedMips.find(tex);
			return it == skippedMips.end() ? 0.f : float(it->second);
		}
		std::unordered_map<u32, u32> globalTexArea;            // TexID -> width*height (prevents 8x8 dummy placeholders overwriting shared stage textures!)
		std::unordered_map<u32, std::string> texNameById;      // TexID -> lowercase name (from tex_db.bin)
		std::unordered_map<std::string, u32> globalTexByName;  // lowercase name -> GLuint
		std::unordered_map<uint64_t, u32> globalTexByHash;     // content hash -> GLuint (deduplicates shared stage/chara textures!)
		std::unordered_map<u32, uint64_t> texHashByGl;         // GLuint -> content hash
		std::unordered_map<u32, u32> texRefCount;              // GLuint -> active owner count
		std::unordered_set<std::string> frameTextureNames;     // lowercase pv_db frame_texture* names -> live scene capture
		std::unordered_set<u32> liveStageTexIds;               // stage_data.bin render_texture TexIDs -> live camera screens
		u32 activeFrameTex = 0;
		bool frameTexValid = false;
		bool frameUsedLiveTex = false;

		CameraState curCam {};
		SceneLighting curLight {};
		bool performerColorEnabled = true;
		bool curTransparentBg = false;
		mat4 curView = mat4(1.0f);
		mat4 curViewInv = mat4(1.0f);
		mat4 curProj = mat4(1.0f);
		mat4 curViewProj = mat4(1.0f);
		std::vector<TransparentDraw> transparentQueue;
		std::string lastError;
	};
}
