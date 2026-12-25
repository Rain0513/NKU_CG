#pragma once
#ifndef __NR_ASSET_MANAGER_HPP__
#define __NR_ASSET_MANAGER_HPP__
#include "asset/Asset.hpp"
#include "importer/TextureImporter.hpp"
#include "utilities/FileFetcher.hpp"
#include "importer/SceneImporterFactory.hpp"
#include "utilities/File.hpp"
#include "server/Server.hpp"
#include <algorithm>
#include <cctype>
#include <utility>
namespace NRenderer
{
    struct AssetManager
    {
        Asset asset;
        // Parse replacements separately: an import failure preserves old assets.
        bool loadScene(const string& path, bool append = false) {
            string extension = File::getFileExtension(path);
            std::transform(extension.begin(), extension.end(), extension.begin(),
                [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
            auto importer = SceneImporterFactory::instance().importer(extension);
            if (!importer) {
                getServer().logger.error("Unsupported scene/model extension: " + extension);
                return false;
            }
            const bool replace = extension == "scn" && !append;
            Asset staged;
            bool success = importer->import(replace ? staged : asset, path);
            if (!success) {
                staged.clearModel(); staged.clearLight();
                getServer().logger.error(importer->getErrorInfo());
                return false;
            }
            if (replace) { clearAll(); asset = std::move(staged); }
            getServer().logger.success(string(replace ? "Replaced scene: " : "Appended asset: ") + path);
            getServer().logger.log("Scene assets: models=" + std::to_string(asset.modelItems.size()) +
                ", primitives=" + std::to_string(asset.nodeItems.size()) +
                ", lights=" + std::to_string(asset.lightItems.size()));
            return true;
        }
        bool importScene(bool append = false) {
            FileFetcher ff;
            auto optPath = ff.fetch("All\0*.scn;*.obj\0");
            if (optPath) {
                return loadScene(*optPath, append);
            }
            return false;
        }
        void importTexture() {
            TextureImporter tImp{};
            FileFetcher ff;
            auto optPath = ff.fetch("image\0*.png;*.jpg\0");
            if (optPath) {
                tImp.import(asset, *optPath);
            }
        }
        void clearAll() {
            asset.clearModel();
            asset.clearLight();
            asset.clearMaterial();
            asset.clearTexture();
        }
        void clearModel() {
            asset.clearModel();
        }
        void clearLight() {
            asset.clearLight();
        }
        // void glGenVaoForAllNodes();
    };
}


#endif
