#pragma once
#include "Types.h"
#include "Graphics/Auth3D/ObjSet.h"
#include <memory>
#include <string>
#include <unordered_map>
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

	struct SceneLighting
	{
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
		vec3 fogColor = vec3(0.72f, 0.84f, 0.96f);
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
	};

	struct GpuMesh
	{
		u32 vao = 0;
		u32 vbo = 0;
		std::string name;
		bool hasSkinning = false;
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
		bool transparent = false;
		u32 blendSrc = 0x0302, blendDst = 0x0303; // GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA
		bool noFog = false, constantLighting = false;
		bool heightFog = false, mappedFog = false;
		bool useVertexColor = false;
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
		bool isSkinned = false;
		std::vector<GpuMesh> meshes;
		std::vector<GpuMaterial> materials;
	};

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
        bool InitGL(i32 width, i32 height);
		void Resize(i32 width, i32 height);
		void DestroyGL();
		void ApplyIblDirections(SceneLighting& light,bool chara=true,bool stage=true) const {
			if (!hasIblDiffCoef) return;
			if (chara) light.charaLightDir=iblLitDir[0];
			if (stage) light.stageLightDir=iblLitDir[1];
		}
		bool LoadIbl(const std::vector<u8>& bytes);

		std::shared_ptr<GpuObjSet> UploadObjSet(const Comfy::Graphics::ObjSet& objSet, bool isCharacter);
		void FreeObjSet(GpuObjSet& gpuSet);
		void RegisterTexDb(const u8* data, size_t size);
		u32 FindGlTexByName(const std::string& lowerName) const;

		void BeginFrame(const CameraState& camera, const SceneLighting& lighting, bool transparentBg = false);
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
		void IncludeShadowCenter(vec3 center) { shadowCenters.push_back(center); }
		void EndFrame();

		bool CaptureRGBA(std::vector<u8>& outRgba, i32& outW, i32& outH) const;

		i32 Width() const { return fbWidth; }
		i32 Height() const { return fbHeight; }
		const std::string& GlVersion() const { return glVersionStr; }
		const std::string& GlRenderer() const { return glRendererStr; }

	private:
		struct TransparentDraw
		{
			const GpuObj* obj = nullptr;
			const GpuMesh* mesh = nullptr;
			const GpuSubMesh* sub = nullptr;
			const GpuMaterial* mat = nullptr;
			mat4 world = mat4(1.0f);
			bool isCharacter = false;
			std::vector<mat4> skinPalette;
			ObjMaterialOverride matOverride;
			f32 distSq = 0.0f;
		};

		bool CreateShaders();
		bool CreateFramebuffers(i32 w, i32 h);
		void DestroyFramebuffers();
		void DrawSubMeshImmediate(
			const GpuMesh& mesh,
			const GpuSubMesh& sub,
			const GpuMaterial& mat,
			const mat4& world,
			bool isCharacter,
			const std::vector<mat4>* skinPalette,
			const ObjMaterialOverride* matOverride = nullptr);
		u32 UploadTexture(const Comfy::Graphics::Tex& tex, bool& outIsBC5);

		i32 fbWidth = 1280;
		i32 fbHeight = 720;
		bool initialized = false;
		bool hasS3TC = false;
		bool hasRGTC = false;
		int outputFramebuffer = 0;
        int outputWidth = 0, outputHeight = 0;
        std::string glVersionStr;
		std::string glRendererStr;

		u32 weatherProgram=0, fogMapFbo=0, fogMapTex=0;
		bool fogMapReady=false;
		void DrawWeather(const StageParticles& particles, int mode);
		void PrepareFogMap();
		u32 mainProgram = 0;
		u32 jointBuffer = 0;
		u32 skyBgProgram = 0;
		u32 bloomBrightProgram = 0;
		u32 bloomBlurProgram = 0;
		u32 tonemapProgram = 0;
        u32 ftEye = 0, ftBatch = 0, ftMin = 0, ftMinNpr = 0, ftScatter = 0;
        u32 skinFbo = 0, skinDepth = 0, skinTex = 0;
        bool skinPass = false, skinReady = false;
        std::unordered_map<std::string,u32> ftMaterials;
        u32 ftQuad = 0, ftParams = 0, ftExtract = 0, ftGaussian = 0, ftNpr = 0, ftYcc = 0, ftLinear = 0, ftLinear2 = 0;
        u32 toneMapLutTex = 0;
        f32 lastLutGamma = -1.0f;
        f32 lastLutSat = -1.0f;
        i32 lastLutSatPow = -1;
		u32 quadVao = 0;
		u32 whiteTex = 0;
		u32 flatNormalTex = 0;
		u32 iblTextures[5] = {};
		vec3 iblLitDir[4] = { vec3(0.0f, 1.0f, 0.0f), vec3(0.0f, 1.0f, 0.0f), vec3(0.0f, -1.0f, 0.0f), vec3(0.0f, 1.0f, 0.0f) };
		vec3 iblLitCol[4] = { vec3(0.5f), vec3(0.5f), vec3(0.15f), vec3(0.0f) };
		mat4 iblDiffCoef[2][3] = {};
		bool hasIblDiffCoef = false;
		void UpdateToneMapLut();

		static constexpr int shadowSize = 1536;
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
		void DrawCharacterShadows();
		u32 hdrFbo = 0;
		u32 hdrColorTex = 0;
		u32 hdrDepthTex = 0, focusProgram = 0;
		std::vector<mat4> exposureHeads;
		u32 ftReduce=0, ftMinify=0, ftMeasure=0, ftAverage=0, ftCone=0, ftComposite=0;
		u32 meterFbo[7]={}, meterTex[7]={}, historyTex=0;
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
		std::unordered_map<u32, u32> globalTexArea;            // TexID -> width*height (prevents 8x8 dummy placeholders overwriting shared stage textures!)
		std::unordered_map<u32, std::string> texNameById;      // TexID -> lowercase name (from tex_db.bin)
		std::unordered_map<std::string, u32> globalTexByName;  // lowercase name -> GLuint

		CameraState curCam {};
		SceneLighting curLight {};
		bool curTransparentBg = false;
		mat4 curView = mat4(1.0f);
		mat4 curProj = mat4(1.0f);
		mat4 curViewProj = mat4(1.0f);
		std::vector<TransparentDraw> transparentQueue;
	};
}
