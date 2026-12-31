#include "PortableRenderer2D.h"
#include <algorithm>
#include <unordered_map>

namespace Comfy::Render
{
	using namespace Graphics;

	namespace
	{
		vec2 GetTexViewTextureOrRegionSize(TexSamplerView texView, const vec4& source)
		{
			return (texView) ? vec2(texView.Texture->GetSize()) : vec2(source.z, source.w);
		}

		class PortableRenderTarget2D final : public RenderTarget2D
		{
		public:
			ComfyTextureID GetTextureID() const override { return {}; }
			std::unique_ptr<u8[]> TakeScreenshot() override
			{
				if (auto backend = Backend.lock())
				{
					ivec2 res {};
					return backend->TakeScreenshot(res);
				}
				return nullptr;
			}
			std::weak_ptr<PortableDsc::IRender2DBackend> Backend;
		};
	}

	struct Renderer2D::Impl
	{
	public:
		static constexpr u32 MaxBatchItemSize = 2048;

		AetRenderer AetRenderer;
		FontRenderer FontRenderer;
		std::shared_ptr<PortableDsc::IRender2DBackend> Backend;
		u32 DrawCallCount = 0;

		const Tex WhiteChipTexture = []
		{
			Tex chip;
			chip.Name = "Renderer2D::WhiteChipTexture";
			auto& mipMap = chip.MipMapsArray.emplace_back().emplace_back();
			mipMap.Size = ivec2(1);
			mipMap.Format = TextureFormat::RGBA8;
			mipMap.DataSize = 1 * sizeof(u32);
			mipMap.Data = std::make_unique<u8[]>(mipMap.DataSize);
			auto* rgbaPixels = reinterpret_cast<u32*>(mipMap.Data.get());
			rgbaPixels[0] = 0xFFFFFFFF;
			return chip;
		}();

		const TexSamplerView WhiteChipTextureView = TexSamplerView(
			&WhiteChipTexture,
			TextureAddressMode::ClampBorder,
			TextureAddressMode::ClampBorder,
			TextureFilter::Point);

		std::vector<Detail::SpriteDrawCallBatch> DrawCallBatches;
		std::vector<Detail::SpriteBatchItem> BatchItems;
		std::vector<Detail::SpriteQuadVertices> SpriteQuadVertices;
		std::vector<Detail::SpriteVertex> SpriteShapeVertices;

		Camera2D* Camera = nullptr;
		RenderTarget2D* RenderTarget = nullptr;

		explicit Impl(Renderer2D& parent) : AetRenderer(parent), FontRenderer(parent)
		{
			DrawCallBatches.reserve(128);
			BatchItems.reserve(MaxBatchItemSize);
			SpriteQuadVertices.reserve(MaxBatchItemSize);
			SpriteShapeVertices.reserve(2048);
		}

		int FindAvailableTextureSlot(Detail::SpriteDrawCallBatch& currentBatch, TexSamplerView texView) const
		{
			for (int i = 0; i < static_cast<int>(MaxSpriteTextureSlots); i++)
			{
				if (!currentBatch.TexViews[i] || currentBatch.TexViews[i] == texView)
					return i;
			}
			return -1;
		}

		bool AreBatchItemsCompatible(const Detail::SpriteBatchItem& item, const Detail::SpriteBatchItem& lastItem) const
		{
			if (item.Primitive != lastItem.Primitive) return false;
			if (item.BlendMode != lastItem.BlendMode) return false;
			if (item.DrawTextBorder != lastItem.DrawTextBorder) return false;

			const bool textureChanged = (item.TexView != lastItem.TexView);
			const bool textureMaskChanged = (item.MaskTexView != lastItem.MaskTexView);
			if ((item.MaskTexView != nullptr || lastItem.MaskTexView != nullptr) && (textureChanged || textureMaskChanged))
				return false;

			if (item.DrawCheckerboard != lastItem.DrawCheckerboard) return false;
			if ((item.ShapeVertexCount > 0) != (lastItem.ShapeVertexCount > 0)) return false;
			return true;
		}

		void InternalCreateDrawCallBatchesFromItems()
		{
			assert(!BatchItems.empty());
			u16 quadIndex = 0;
			DrawCallBatches.emplace_back(0, 1, quadIndex).TexViews[0] = BatchItems.front().TexView;
			if (BatchItems.front().ShapeVertexCount == 0)
				quadIndex++;

			for (u16 itemIndex = 1; itemIndex < static_cast<u16>(BatchItems.size()); itemIndex++)
			{
				const auto& item = BatchItems[itemIndex];
				const auto& lastItem = BatchItems[DrawCallBatches.back().ItemIndex];

				if (int availableTextureIndex = FindAvailableTextureSlot(DrawCallBatches.back(), item.TexView); availableTextureIndex >= 0)
				{
					if (AreBatchItemsCompatible(item, lastItem))
					{
						DrawCallBatches.back().ItemCount++;
					}
					else
					{
						DrawCallBatches.emplace_back(itemIndex, 1, quadIndex);
						availableTextureIndex = 0;
					}

					if (item.ShapeVertexCount > 0)
					{
						for (size_t i = 0; i < item.ShapeVertexCount; i++)
							SpriteShapeVertices[item.ShapeVertexIndex + i].TextureIndex = availableTextureIndex;
						quadIndex--;
					}
					else
					{
						SpriteQuadVertices[quadIndex].SetTextureIndices(availableTextureIndex);
					}

					DrawCallBatches.back().TexViews[availableTextureIndex] = item.TexView;
				}
				else
				{
					if (item.ShapeVertexCount > 0)
						quadIndex--;
					DrawCallBatches.emplace_back(itemIndex, 1, quadIndex).TexViews[0] = item.TexView;
				}
				quadIndex++;
			}
		}

		void InternalClearItems()
		{
			DrawCallBatches.clear();
			BatchItems.clear();
			SpriteQuadVertices.clear();
			SpriteShapeVertices.clear();
		}

		void InternalFlushRenderBatches()
		{
			if (BatchItems.empty())
				return;

			InternalCreateDrawCallBatchesFromItems();
			if (Backend && Camera)
				Backend->DrawBatches(*Camera, DrawCallBatches, BatchItems, SpriteQuadVertices, SpriteShapeVertices);
			DrawCallCount += static_cast<u32>(DrawCallBatches.size());
			InternalClearItems();
		}

		Detail::SpriteBatchItemVertexView InternalCheckFlushAddSpriteQuadAndItem()
		{
			if (BatchItems.size() >= MaxBatchItemSize)
				InternalFlushRenderBatches();
			return { &BatchItems.emplace_back(), &SpriteQuadVertices.emplace_back() };
		}

		void InternalDraw(const RenderCommand2D& command, bool alwaysSetTexCoords = false)
		{
			Detail::SpriteBatchItemVertexView pair = InternalCheckFlushAddSpriteQuadAndItem();
			pair.Item->TexView = (command.TexView) ? command.TexView : WhiteChipTextureView;
			pair.Item->MaskTexView = nullptr;
			pair.Item->Primitive = PrimitiveType::Triangles;
			pair.Item->BlendMode = command.BlendMode;
			pair.Item->DrawTextBorder = command.DrawTextBorder;
			pair.Item->DrawCheckerboard = false;
			pair.Item->ShapeVertexIndex = 0;
			pair.Item->ShapeVertexCount = 0;

			pair.Vertices->SetValues(
				command.Position,
				command.SourceRegion,
				GetTexViewTextureOrRegionSize(command.TexView, command.SourceRegion),
				-command.Origin,
				command.Rotation,
				command.Scale,
				command.CornerColors.data(),
				(command.TexView != nullptr) || alwaysSetTexCoords,
				(command.TexView != nullptr && command.TexView.Texture != nullptr) ? command.TexView.Texture->GPU_FlipY : false);
		}

		void InternalDraw(const RenderCommand2D& command, const RenderCommand2D& commandMask)
		{
			Detail::SpriteBatchItemVertexView pair = InternalCheckFlushAddSpriteQuadAndItem();
			pair.Item->TexView = (command.TexView) ? command.TexView : WhiteChipTextureView;
			auto colors=command.CornerColors;
			for (size_t i=0;i<colors.size();++i) colors[i].a*=commandMask.CornerColors[i].a;
			pair.Item->MaskTexView = (commandMask.TexView) ? commandMask.TexView : WhiteChipTextureView;
			pair.Item->Primitive = PrimitiveType::Triangles;
			pair.Item->BlendMode = command.BlendMode;
			pair.Item->DrawTextBorder = command.DrawTextBorder;
			pair.Item->DrawCheckerboard = false;
			pair.Item->ShapeVertexIndex = 0;
			pair.Item->ShapeVertexCount = 0;

			pair.Vertices->SetValues(
				commandMask.Position,
				commandMask.SourceRegion,
				GetTexViewTextureOrRegionSize(commandMask.TexView, commandMask.SourceRegion),
				-commandMask.Origin,
				commandMask.Rotation,
				commandMask.Scale,
				colors.data(),
				commandMask.TexView != nullptr,
				(commandMask.TexView != nullptr && commandMask.TexView.Texture != nullptr) ? commandMask.TexView.Texture->GPU_FlipY : false);

			pair.Vertices->SetTexMaskCoords(
				command.TexView,
				command.Position,
				command.Scale,
				command.Origin + vec2(command.SourceRegion.x, command.SourceRegion.y),
				command.Rotation,
				commandMask.Position,
				commandMask.Scale,
				commandMask.Origin,
				commandMask.Rotation,
				commandMask.SourceRegion);
		}

		void InternalDrawVertices(const PositionTextureColorVertex* vertices, size_t vertexCount, TexSamplerView texView, AetBlendMode blendMode, PrimitiveType primitive)
		{
			assert(vertices != nullptr && vertexCount > 0 && vertexCount < std::numeric_limits<u16>::max());
			if (BatchItems.size() >= MaxBatchItemSize)
				InternalFlushRenderBatches();

			auto& batchItem = BatchItems.emplace_back();
			batchItem.TexView = (texView) ? texView : WhiteChipTextureView;
			batchItem.MaskTexView = nullptr;
			batchItem.Primitive = primitive;
			batchItem.BlendMode = blendMode;
			batchItem.DrawTextBorder = false;
			batchItem.DrawCheckerboard = false;
			batchItem.ShapeVertexIndex = static_cast<u16>(SpriteShapeVertices.size());
			batchItem.ShapeVertexCount = static_cast<u16>(vertexCount);

			for (size_t i = 0; i < vertexCount; i++)
			{
				const auto& sourceVertex = vertices[i];
				auto& spriteVertex = SpriteShapeVertices.emplace_back();
				spriteVertex.Position = sourceVertex.Position;
				spriteVertex.TextureCoordinates = sourceVertex.TextureCoordinates;
				spriteVertex.TextureMaskCoordinates = vec2(0.0f);
				spriteVertex.Color = Detail::ColorVec4ToU32(sourceVertex.Color);
				spriteVertex.TextureIndex = 0;
			}
		}
	};

	namespace
	{
		std::unordered_map<const Renderer2D*, std::shared_ptr<PortableDsc::IRender2DBackend>*> g_backendSlotMap;
	}

	Renderer2D::Renderer2D() : impl(std::make_unique<Impl>(*this))
	{
		g_backendSlotMap[this] = &impl->Backend;
	}

	Renderer2D::~Renderer2D()
	{
		g_backendSlotMap.erase(this);
	}

	void Renderer2D::Begin(Camera2D& camera, RenderTarget2D& renderTarget)
	{
		assert(impl->Camera == nullptr);
		impl->DrawCallCount = 0;
		impl->Camera = &camera;
		impl->RenderTarget = &renderTarget;
		camera.UpdateMatrices();
		if (impl->Backend)
		{
			if (auto* rt = static_cast<PortableRenderTarget2D*>(&renderTarget))
				rt->Backend = impl->Backend;
			impl->Backend->BeginFrame(camera, renderTarget.Param);
		}
	}

	void Renderer2D::Draw(const RenderCommand2D& command) { impl->InternalDraw(command); }
	void Renderer2D::Draw(const RenderCommand2D& command, const RenderCommand2D& commandMask) { impl->InternalDraw(command, commandMask); }

	void Renderer2D::DrawLine(vec2 start, vec2 end, const vec4& color, float thickness)
	{
		const auto edge = (end - start);
		RenderCommand2D command;
		command.Origin = vec2(0.0f, thickness / 2.0f);
		command.Position = start;
		command.Rotation = glm::degrees(glm::atan(edge.y, edge.x));
		command.SourceRegion = vec4(0.0f, 0.0f, glm::distance(start, end), thickness);
		command.CornerColors = { color, color, color, color };
		impl->InternalDraw(command);
	}

	void Renderer2D::DrawLine(vec2 start, float angle, float length, const vec4& color, float thickness)
	{
		RenderCommand2D command;
		command.Origin = vec2(0.0f, thickness / 2.0f);
		command.Position = start;
		command.Rotation = angle;
		command.SourceRegion = vec4(0.0f, 0.0f, length, thickness);
		command.CornerColors = { color, color, color, color };
		impl->InternalDraw(command);
	}

	void Renderer2D::DrawRect(vec2 topLeft, vec2 topRight, vec2 bottomLeft, vec2 bottomRight, const vec4& color, float thickness)
	{
		DrawLine(topLeft, topRight, color, thickness);
		DrawLine(topRight, bottomRight, color, thickness);
		DrawLine(bottomRight, bottomLeft, color, thickness);
		DrawLine(bottomLeft, topLeft, color, thickness);
	}

	void Renderer2D::DrawRectCheckerboard(vec2 position, vec2 size, vec2 origin, float rotation, vec2 scale, const vec4& color, float precision)
	{
		RenderCommand2D command;
		command.Origin = origin;
		command.Position = position;
		command.Rotation = rotation;
		command.Scale = scale;
		command.SourceRegion = vec4(0.0f, 0.0f, size);
		command.CornerColors = { color, color, color, color };
		impl->InternalDraw(command, true);
		impl->BatchItems.back().DrawCheckerboard = true;
		impl->BatchItems.back().CheckerboardSize = (size * scale * precision);
	}

	void Renderer2D::DrawVertices(const PositionTextureColorVertex* vertices, size_t vertexCount, TexSamplerView texView, AetBlendMode blendMode, PrimitiveType primitive)
	{
		if (vertices == nullptr || vertexCount == 0)
			return;
		impl->InternalDrawVertices(vertices, vertexCount, texView, blendMode, primitive);
	}

	AetRenderer& Renderer2D::Aet() { return impl->AetRenderer; }
	FontRenderer& Renderer2D::Font() { return impl->FontRenderer; }

	void Renderer2D::UploadToGPUFreeCPUMemory(Graphics::SprSet& sprSet)
	{
		UploadToGPUFreeCPUMemory(sprSet.TexSet);
	}

	void Renderer2D::UploadToGPUFreeCPUMemory(Graphics::TexSet& texSet)
	{
		for (auto& tex : texSet.Textures)
		{
			if (tex != nullptr)
				UploadToGPUFreeCPUMemory(*tex);
		}
	}

	void Renderer2D::UploadToGPUFreeCPUMemory(Graphics::Tex& tex)
	{
		if (impl->Backend)
			impl->Backend->UploadTexture(tex);
		for (auto& mipMaps : tex.MipMapsArray)
		{
			for (auto& mip : mipMaps)
			{
				mip.DataSize = 0;
				mip.Data = nullptr;
			}
		}
	}

	const Camera2D& Renderer2D::GetCamera() const
	{
		assert(impl->Camera != nullptr);
		return *impl->Camera;
	}

	RenderTarget2D& Renderer2D::GetRenderTarget() const
	{
		assert(impl->RenderTarget != nullptr);
		return *impl->RenderTarget;
	}

	std::unique_ptr<RenderTarget2D> Renderer2D::CreateRenderTarget()
	{
		return std::make_unique<PortableRenderTarget2D>();
	}

	void Renderer2D::End()
	{
		assert(impl->Camera != nullptr);
		impl->InternalFlushRenderBatches();
		if (impl->Backend && impl->RenderTarget)
			impl->Backend->EndFrame(impl->RenderTarget->Param);
		impl->Camera = nullptr;
		impl->RenderTarget = nullptr;
	}
}

namespace Comfy::PortableDsc
{
	void SetRenderer2DBackend(Render::Renderer2D& renderer, std::shared_ptr<IRender2DBackend> backend)
	{
		if (auto it = Render::g_backendSlotMap.find(&renderer); it != Render::g_backendSlotMap.end() && it->second)
			*it->second = std::move(backend);
	}

	std::shared_ptr<IRender2DBackend> GetRenderer2DBackend(const Render::Renderer2D& renderer)
	{
		if (auto it = Render::g_backendSlotMap.find(&renderer); it != Render::g_backendSlotMap.end() && it->second)
			return *it->second;
		return nullptr;
	}
}
