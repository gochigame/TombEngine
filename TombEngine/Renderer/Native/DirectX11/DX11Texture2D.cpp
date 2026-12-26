#include "framework.h"

#ifdef SDL_PLATFORM_WIN32

#include "Renderer/Native/DirectX11/DX11Texture2D.h"
#include "Renderer/Native/DirectX11/DX11ErrorHelper.h"
#include "Renderer/Native/DirectX11/DX11Utils.h"
#include "Specific/trutils.h"
#include <wincodec.h>

namespace TEN::Renderer::Native::DirectX11
{
	DX11Texture2D::DX11Texture2D(ID3D11Device* device, int width, int height, DXGI_FORMAT format, void* data, bool isDynamic)
	{
		HRESULT res;

		_width = width;
		_height = height;

		// Texture
		auto desc = D3D11_TEXTURE2D_DESC{};
		desc.Width = width;
		desc.Height = height;
		desc.Format = format;
		desc.MiscFlags = 0;
		desc.MipLevels = 1;
		desc.ArraySize = 1;
		desc.BindFlags = D3D11_BIND_SHADER_RESOURCE;
		desc.SampleDesc.Count = 1;
		desc.SampleDesc.Quality = 0;

		if (isDynamic)
		{
			desc.Usage = D3D11_USAGE_DYNAMIC;
			desc.CPUAccessFlags = D3D11_CPU_ACCESS_WRITE;
		}
		else
		{
			desc.Usage = D3D11_USAGE_DEFAULT;
			desc.CPUAccessFlags = 0;
		}

		if (data != nullptr)
		{
			auto subresourceData = D3D11_SUBRESOURCE_DATA{};
			subresourceData.pSysMem = data;
			subresourceData.SysMemPitch = GetBytesPerPixel(format) * width;
			subresourceData.SysMemSlicePitch = 0;
		
			res = device->CreateTexture2D(&desc, &subresourceData, _texture.GetAddressOf());
		}
		else
		{
			res = device->CreateTexture2D(&desc, nullptr, _texture.GetAddressOf());
		}

		throwIfFailed(res, device,
			"CreateTexture2D (" + std::to_string(width) + "x" + std::to_string(height) +
			" " + DXGIFormatToString(format) + "):");

		// SRV
		auto shaderDesc = D3D11_SHADER_RESOURCE_VIEW_DESC{};
		shaderDesc.Format = desc.Format;
		shaderDesc.ViewDimension = D3D11_SRV_DIMENSION_TEXTURE2D;
		shaderDesc.Texture2D.MostDetailedMip = 0;
		shaderDesc.Texture2D.MipLevels = 1;

		res = device->CreateShaderResourceView(_texture.Get(), &shaderDesc, _shaderResourceView.GetAddressOf());
		throwIfFailed(res, device,
			"CreateSRV for Texture2D (" + std::to_string(width) + "x" + std::to_string(height) + "):");

		int vramSize = ComputeTextureSize(width, height, 1, 1, format);
		_vram = VRAMAllocation(VRAMCategory::Texture, vramSize,
			"Texture2D allocated: " + std::to_string(width) + "x" + std::to_string(height) +
			" " + DXGIFormatToString(format) +
			" (" + BytesToMBString(vramSize) + " MB)");
	}

	DX11Texture2D::DX11Texture2D(ID3D11Device* device, const std::string& fileName)
	{
		HRESULT res;

		ComPtr<ID3D11Resource> resource;
		ID3D11DeviceContext* context = nullptr;
		device->GetImmediateContext(&context);

		auto wFileName = TEN::Utils::ToWString(fileName);
		res = CreateWICTextureFromFile(device, context, wFileName.c_str(), resource.GetAddressOf(), _shaderResourceView.GetAddressOf(), (size_t)0);
		throwIfFailed(res, "Opening Texture file '" + fileName + "': ");

		res = resource->QueryInterface(_texture.GetAddressOf());
		throwIfFailed(res, device, "QueryInterface for Texture2D from file:");

		D3D11_TEXTURE2D_DESC desc;
		_texture->GetDesc(&desc);

		_width = desc.Width;
		_height = desc.Height;

		int vramSize = ComputeTextureSize(desc.Width, desc.Height, desc.ArraySize, desc.MipLevels, desc.Format);
		_vram = VRAMAllocation(VRAMCategory::Texture, vramSize,
			"Texture2D allocated: " + std::to_string(desc.Width) + "x" + std::to_string(desc.Height) +
			" " + DXGIFormatToString(desc.Format) + " mips=" + std::to_string(desc.MipLevels) +
			" (" + BytesToMBString(vramSize) + " MB)");
	}

	static bool DecodePNG(const unsigned char* data, int dataSize, DecodedImage& image)
	{
		ComPtr<IWICImagingFactory> factory;
		ComPtr<IWICStream> stream;
		ComPtr<IWICBitmapDecoder> decoder;
		ComPtr<IWICBitmapFrameDecode> frame;
		ComPtr<IWICMetadataQueryReader> metadata;
		ComPtr<IWICFormatConverter> converter;
		auto pixelFormat = WICPixelFormatGUID{};

		if (dataSize < 1 || data[0] != 0x89 ||
			FAILED(CoCreateInstance(CLSID_WICImagingFactory, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(factory.GetAddressOf()))) ||
			FAILED(factory->CreateStream(stream.GetAddressOf())) ||
			FAILED(stream->InitializeFromMemory(const_cast<BYTE*>(data), dataSize)) ||
			FAILED(factory->CreateDecoderFromStream(stream.Get(), nullptr, WICDecodeMetadataCacheOnDemand, decoder.GetAddressOf())) ||
			FAILED(decoder->GetFrame(0, frame.GetAddressOf())) ||
			FAILED(frame->GetSize(&image.Width, &image.Height)) ||
			FAILED(frame->GetPixelFormat(&pixelFormat)) ||
			(pixelFormat != GUID_WICPixelFormat32bppBGRA && pixelFormat != GUID_WICPixelFormat24bppBGR) ||
			FAILED(factory->CreateFormatConverter(converter.GetAddressOf())) ||
			FAILED(converter->Initialize(frame.Get(), GUID_WICPixelFormat32bppRGBA, WICBitmapDitherTypeNone, nullptr, 0, WICBitmapPaletteTypeCustom)) ||
			std::max(image.Width, image.Height) > D3D11_REQ_TEXTURE2D_U_OR_V_DIMENSION)
		{
			return false;
		}

		// CreateWICTextureFromMemory() may make these sRGB textures.
		auto value = PROPVARIANT{};
		if (SUCCEEDED(frame->GetMetadataQueryReader(metadata.GetAddressOf())) &&
			(SUCCEEDED(metadata->GetMetadataByName(L"/sRGB/RenderingIntent", &value)) ||
			 SUCCEEDED(metadata->GetMetadataByName(L"/gAMA/ImageGamma", &value))))
		{
			return false;
		}

		UINT rowPitch = image.Width * 4;
		UINT imageSize = rowPitch * image.Height;
		image.Pixels.reset(new (std::nothrow) unsigned char[imageSize]);
		return (image.Pixels != nullptr && SUCCEEDED(converter->CopyPixels(nullptr, rowPitch, imageSize, image.Pixels.get())));
	}

	DecodedImage DecodePNG(const unsigned char* data, int dataSize)
	{
		auto image = DecodedImage{};
		HRESULT res = CoInitializeEx(nullptr, COINIT_MULTITHREADED);

		if (!DecodePNG(data, dataSize, image))
			image.Pixels.reset();

		if (SUCCEEDED(res))
			CoUninitialize();

		return image;
	}

	DX11Texture2D::DX11Texture2D(ID3D11Device* device, int dataSize, unsigned char* data, const DecodedImage& image)
	{
		HRESULT res;

		ComPtr<ID3D11Resource> resource;
		ID3D11DeviceContext* context = nullptr;
		device->GetImmediateContext(&context);

		if (data[0] == 0x44 && data[1] == 0x44 && data[2] == 0x53)
		{
			// DDS texture (mipmaps are pre-authored by the level editor).
			res = CreateDDSTextureFromMemory(
				device,
				data,
				dataSize,
				resource.GetAddressOf(),
				_shaderResourceView.GetAddressOf());
			throwIfFailed(res, device, "CreateDDSTextureFromMemory (" + std::to_string(dataSize) + " bytes):");
		}
		else if (image.Pixels != nullptr)
		{
			// PNG texture decoded ahead (mipmaps generated on GPU).
			auto desc = CD3D11_TEXTURE2D_DESC(DXGI_FORMAT_R8G8B8A8_UNORM, image.Width, image.Height, 1, 0,
				D3D11_BIND_SHADER_RESOURCE | D3D11_BIND_RENDER_TARGET);
			desc.MiscFlags = D3D11_RESOURCE_MISC_GENERATE_MIPS;

			ComPtr<ID3D11Texture2D> texture;
			res = device->CreateTexture2D(&desc, nullptr, texture.GetAddressOf());
			throwIfFailed(res, device, "CreateTexture2D (" + std::to_string(dataSize) + " bytes):");

			res = device->CreateShaderResourceView(texture.Get(), nullptr, _shaderResourceView.GetAddressOf());
			throwIfFailed(res, device, "CreateSRV for Texture2D (" + std::to_string(dataSize) + " bytes):");

			context->UpdateSubresource(texture.Get(), 0, nullptr, image.Pixels.get(), image.Width * 4, 0);
			context->GenerateMips(_shaderResourceView.Get());
			resource = texture;
		}
		else
		{
			// PNG legacy texture (mipmaps generated on GPU).
			res = CreateWICTextureFromMemory(
				device,
				context,
				data,
				dataSize,
				resource.GetAddressOf(),
				_shaderResourceView.GetAddressOf());
			throwIfFailed(res, device, "CreateWICTextureFromMemory (" + std::to_string(dataSize) + " bytes):");

			context->GenerateMips(_shaderResourceView.Get());
		}

		res = resource->QueryInterface(_texture.GetAddressOf());
		throwIfFailed(res, device, "QueryInterface for Texture2D from memory:");

		D3D11_TEXTURE2D_DESC desc;
		_texture->GetDesc(&desc);

		_width = desc.Width;
		_height = desc.Height;

		int vramSize = ComputeTextureSize(desc.Width, desc.Height, desc.ArraySize, desc.MipLevels, desc.Format);
		_vram = VRAMAllocation(VRAMCategory::Texture, vramSize,
			"Texture2D allocated: " + std::to_string(desc.Width) + "x" + std::to_string(desc.Height) +
			" " + DXGIFormatToString(desc.Format) + " mips=" + std::to_string(desc.MipLevels) +
			" (" + BytesToMBString(vramSize) + " MB)");
	}
}

#endif
