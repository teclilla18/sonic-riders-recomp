#pragma once

#include <d3d11.h>
#include <filesystem>

namespace modkit_viewer {

bool load(const std::filesystem::path& path);
void clear();
void reset_camera();
void orbit(float dx, float dy);
void zoom(float wheel);
ID3D11ShaderResourceView* picture(ID3D11Device* device, ID3D11DeviceContext* context);

}
