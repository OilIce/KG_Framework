#pragma once

#include "includes.h"

struct ObjVertex {
  DirectX::XMFLOAT3 Position;
  DirectX::XMFLOAT3 Normal;
};

struct ObjMesh {
  std::vector<ObjVertex> Vertices;
  std::vector<std::uint32_t> Indices;
};

class ObjLoader {
 public:
  static ObjMesh Load(const std::filesystem::path& path) {
    std::ifstream file(path);
    if (!file)
      throw std::runtime_error("Could not open OBJ file: " + path.string());

    std::vector<DirectX::XMFLOAT3> positions;
    std::vector<DirectX::XMFLOAT3> normals;
    ObjMesh mesh;

    std::string line;
    std::size_t lineNumber = 0;

    while (std::getline(file, line)) {
      ++lineNumber;
      if (lineNumber == 1 && line.size() >= 3 &&
          static_cast<unsigned char>(line[0]) == 0xEF &&
          static_cast<unsigned char>(line[1]) == 0xBB &&
          static_cast<unsigned char>(line[2]) == 0xBF) {
        line.erase(0, 3);
      }

      std::istringstream stream(line);
      std::string command;
      stream >> command;

      if (command.empty() || command[0] == '#') continue;

      if (command == "v") {
        DirectX::XMFLOAT3 position{};
        if (!(stream >> position.x >> position.y >> position.z) ||
            !std::isfinite(position.x) || !std::isfinite(position.y) ||
            !std::isfinite(position.z)) {
          ThrowParseError(path, lineNumber, "invalid vertex position");
        }

        positions.push_back(position);
      } else if (command == "vn") {
        DirectX::XMFLOAT3 normal{};
        if (!(stream >> normal.x >> normal.y >> normal.z))
          ThrowParseError(path, lineNumber, "invalid vertex normal");

        normals.push_back(Normalize(normal, path, lineNumber));
      } else if (command == "f") {
        std::vector<FaceVertex> face;
        std::string token;

        while (stream >> token) {
          if (!token.empty() && token[0] == '#') break;

          face.push_back(ParseFaceVertex(token, positions.size(),
                                         normals.size(), path, lineNumber));
        }

        if (face.size() < 3)
          ThrowParseError(path, lineNumber,
                          "a face must contain at least three vertices");

        const DirectX::XMFLOAT3 faceNormal = ComputeFaceNormal(
            positions[face[0].PositionIndex], positions[face[1].PositionIndex],
            positions[face[2].PositionIndex], path, lineNumber);

        if (mesh.Vertices.size() + face.size() >
            static_cast<std::size_t>(
                std::numeric_limits<std::uint32_t>::max())) {
          ThrowParseError(path, lineNumber, "model contains too many vertices");
        }

        const std::uint32_t firstVertex =
            static_cast<std::uint32_t>(mesh.Vertices.size());

        for (const FaceVertex& faceVertex : face) {
          const DirectX::XMFLOAT3 normal = faceVertex.HasNormal
                                               ? normals[faceVertex.NormalIndex]
                                               : faceNormal;

          mesh.Vertices.push_back(
              {positions[faceVertex.PositionIndex], normal});
        }

        for (std::uint32_t i = 1;
             i + 1 < static_cast<std::uint32_t>(face.size()); ++i) {
          mesh.Indices.push_back(firstVertex);
          mesh.Indices.push_back(firstVertex + i);
          mesh.Indices.push_back(firstVertex + i + 1);
        }
      }
    }

    if (mesh.Vertices.empty() || mesh.Indices.empty())
      throw std::runtime_error("OBJ file contains no renderable faces: " +
                               path.string());

    NormalizeToUnitSize(mesh);
    return mesh;
  }

 private:
  struct FaceVertex {
    std::size_t PositionIndex = 0;
    std::size_t NormalIndex = 0;
    bool HasNormal = false;
  };

  static void ThrowParseError(const std::filesystem::path& path,
                              std::size_t lineNumber, const char* reason) {
    std::ostringstream message;
    message << "OBJ parse error in " << path.string() << " at line "
            << lineNumber << ": " << reason;
    throw std::runtime_error(message.str());
  }

  static int ParseInteger(std::string_view text,
                          const std::filesystem::path& path,
                          std::size_t lineNumber) {
    if (text.empty()) ThrowParseError(path, lineNumber, "missing face index");

    std::string value(text);
    std::size_t parsedCharacters = 0;
    int result = 0;

    try {
      result = std::stoi(value, &parsedCharacters);
    } catch (...) {
      ThrowParseError(path, lineNumber, "invalid face index");
    }

    if (parsedCharacters != value.size() || result == 0)
      ThrowParseError(path, lineNumber, "invalid or zero face index");

    return result;
  }

  static std::size_t ResolveIndex(int objIndex, std::size_t elementCount,
                                  const std::filesystem::path& path,
                                  std::size_t lineNumber) {
    const long long resolved =
        objIndex > 0 ? static_cast<long long>(objIndex) - 1
                     : static_cast<long long>(elementCount) + objIndex;

    if (resolved < 0 || resolved >= static_cast<long long>(elementCount))
      ThrowParseError(path, lineNumber, "face index is out of range");

    return static_cast<std::size_t>(resolved);
  }

  static FaceVertex ParseFaceVertex(const std::string& token,
                                    std::size_t positionCount,
                                    std::size_t normalCount,
                                    const std::filesystem::path& path,
                                    std::size_t lineNumber) {
    const std::size_t firstSlash = token.find('/');
    const std::string_view positionPart =
        firstSlash == std::string::npos
            ? std::string_view(token)
            : std::string_view(token).substr(0, firstSlash);

    FaceVertex result{};
    result.PositionIndex =
        ResolveIndex(ParseInteger(positionPart, path, lineNumber),
                     positionCount, path, lineNumber);

    if (firstSlash == std::string::npos) return result;

    const std::size_t secondSlash = token.find('/', firstSlash + 1);
    if (secondSlash == std::string::npos || secondSlash + 1 == token.size())
      return result;

    const std::string_view normalPart =
        std::string_view(token).substr(secondSlash + 1);

    result.NormalIndex =
        ResolveIndex(ParseInteger(normalPart, path, lineNumber), normalCount,
                     path, lineNumber);
    result.HasNormal = true;
    return result;
  }

  static DirectX::XMFLOAT3 Normalize(const DirectX::XMFLOAT3& value,
                                     const std::filesystem::path& path,
                                     std::size_t lineNumber) {
    const float lengthSquared =
        value.x * value.x + value.y * value.y + value.z * value.z;

    if (!std::isfinite(lengthSquared) || lengthSquared < 1.0e-12f)
      ThrowParseError(path, lineNumber, "normal has zero or invalid length");

    const float inverseLength = 1.0f / std::sqrt(lengthSquared);
    return {value.x * inverseLength, value.y * inverseLength,
            value.z * inverseLength};
  }

  static DirectX::XMFLOAT3 ComputeFaceNormal(const DirectX::XMFLOAT3& a,
                                             const DirectX::XMFLOAT3& b,
                                             const DirectX::XMFLOAT3& c,
                                             const std::filesystem::path& path,
                                             std::size_t lineNumber) {
    const DirectX::XMFLOAT3 edge1{b.x - a.x, b.y - a.y, b.z - a.z};
    const DirectX::XMFLOAT3 edge2{c.x - a.x, c.y - a.y, c.z - a.z};

    const DirectX::XMFLOAT3 crossProduct{edge1.y * edge2.z - edge1.z * edge2.y,
                                         edge1.z * edge2.x - edge1.x * edge2.z,
                                         edge1.x * edge2.y - edge1.y * edge2.x};

    return Normalize(crossProduct, path, lineNumber);
  }

  static void NormalizeToUnitSize(ObjMesh& mesh) {
    DirectX::XMFLOAT3 minimum = mesh.Vertices.front().Position;
    DirectX::XMFLOAT3 maximum = mesh.Vertices.front().Position;

    for (const ObjVertex& vertex : mesh.Vertices) {
      const auto& p = vertex.Position;
      minimum.x = (std::min)(minimum.x, p.x);
      minimum.y = (std::min)(minimum.y, p.y);
      minimum.z = (std::min)(minimum.z, p.z);
      maximum.x = (std::max)(maximum.x, p.x);
      maximum.y = (std::max)(maximum.y, p.y);
      maximum.z = (std::max)(maximum.z, p.z);
    }

    const DirectX::XMFLOAT3 center{(minimum.x + maximum.x) * 0.5f,
                                   (minimum.y + maximum.y) * 0.5f,
                                   (minimum.z + maximum.z) * 0.5f};

    const float width = maximum.x - minimum.x;
    const float height = maximum.y - minimum.y;
    const float depth = maximum.z - minimum.z;
    const float largestExtent = (std::max)(width, (std::max)(height, depth));

    if (!std::isfinite(largestExtent) || largestExtent < 1.0e-8f)
      throw std::runtime_error("OBJ model has invalid or zero size.");

    const float scale = 2.0f / largestExtent;

    for (ObjVertex& vertex : mesh.Vertices) {
      vertex.Position.x = (vertex.Position.x - center.x) * scale;
      vertex.Position.y = (vertex.Position.y - center.y) * scale;
      vertex.Position.z = (vertex.Position.z - center.z) * scale;
    }
  }
};
