// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include "meshshade/character_fit.hpp"
#include "meshshade/raster.hpp"
#include <glm/mat3x3.hpp>
#include <glm/mat4x4.hpp>
#include <functional>
#include <memory>
#include <optional>
#include <string>

namespace meshshade {

// Seven numbers place a photograph. Points are centimetres around the pivot of the set, x towards the left of the
// subject, y to the front and z up. The turns are applied in the order yaw, pitch, roll.
struct PhotoCamera {
    double pitch{}, yaw{}, roll{}; // Radians.
    double scale = 20;             // Pixels per centimetre at the pivot.
    glm::dvec2 centre{};           // Pixel of the pivot.
    double distance = 167;         // Centimetres between the eye and the pivot.
    bool operator==(const PhotoCamera&) const = default;
};

// Rows are the directions right, towards the eye and up.
glm::dmat3 photo_rotation(const PhotoCamera& camera);

// A place on the surface, kept by its triangle.
struct SurfaceAnchor {
    std::array<std::uint32_t, 3> vertices{};
    glm::vec3 weights{1, 0, 0};
    bool operator==(const SurfaceAnchor&) const = default;
};

struct PhotoLandmark {
    std::string name;
    glm::dvec2 pixel{};
    SurfaceAnchor point;
    double weight = 1;
    bool operator==(const PhotoLandmark&) const = default;
};

struct PhotoContour {
    std::string name;
    std::vector<glm::dvec2> points;
    glm::dvec2 outside{};              // Direction leaving the subject, or a pixel inside it when from_inside is set.
    bool from_inside{};
    double thickness{};                // Millimetres of hair or cloth between the skin and the traced line.
    std::string zone;                  // Part of the model whose edge was traced. Empty means all of it.
    bool operator==(const PhotoContour&) const = default;
};

struct PhotoView {
    std::string name, image;           // UTF-8 path.
    glm::ivec2 size{};
    PhotoCamera camera;
    bool solved{};
    std::optional<double> expected_yaw;
    double yaw_tolerance = .3;
    double expected_distance = 167;    // Centimetres.
    std::vector<PhotoLandmark> landmarks;
    std::vector<PhotoContour> contours;
    bool operator==(const PhotoView&) const = default;
};
inline constexpr std::size_t max_photo_views = 32, max_photo_marks = 1024, max_contour_points = 65536;

struct PhotoSet {
    std::optional<glm::dvec3> origin;  // Centimetres. Without one, the first solve centres the pivot on the landmarks.
    glm::dvec3 pivot{0, 6, -3};
    bool front_y{};                    // The model looks towards +Y instead of -Y.
    std::vector<PhotoView> views;
    bool operator==(const PhotoSet&) const = default;

    // Local metres to centimetres around the pivot, and back.
    glm::dvec3 to_photo(glm::vec3 point) const {
        return glm::dvec3(point.x, front_y ? point.y : -point.y, point.z) * 100. - origin.value_or(glm::dvec3(0)) - pivot;
    }
    glm::dvec3 vector_to_model(glm::dvec3 v) const { return glm::dvec3(v.x, front_y ? v.y : -v.y, v.z) * .01; }
    glm::dvec3 to_model(glm::dvec3 q) const { return vector_to_model(q + pivot + origin.value_or(glm::dvec3(0))); }
};

class PhotoProjection {
public:
    PhotoProjection(const PhotoSet& set, const PhotoCamera& camera);
    // Pixels, then the inverse of the depth in centimetres.
    ScreenPoint operator()(glm::vec3 point) const { return project(set_.to_photo(point)); }
    ScreenPoint project(glm::dvec3 q) const;
    double scale() const { return camera_.scale; }
    // Pixels per centimetre at a projected point.
    double scale_at(const ScreenPoint& p) const { return camera_.scale * camera_.distance * p.z; }
    // Change of the two pixel coordinates for a move of the point in model metres.
    std::array<glm::dvec3, 2> derivative(glm::vec3 point) const;
    std::vector<ScreenPoint> all(const Mesh& mesh) const;

private:
    PhotoSet set_; // Without its views.
    PhotoCamera camera_;
    glm::dmat3 rotation_;
};

// Vulkan clip space with reversed depth. Column vectors, local model metres. The window is in photo pixels.
glm::mat4 photo_clip(const PhotoSet& set, const PhotoCamera& camera, std::array<double, 4> window);
glm::vec3 photo_eye(const PhotoSet& set, const PhotoCamera& camera);

struct LandmarkError {
    std::string name;
    double mm{};
    glm::dvec2 model{}; // Pixel of the model point.
};
inline constexpr double misplaced_landmark_mm = 6;
glm::vec3 anchor_position(const Mesh& mesh, const SurfaceAnchor& anchor);
std::vector<LandmarkError> landmark_errors(const PhotoSet& set, const PhotoView& view, const Mesh& mesh);
double rms(std::span<const LandmarkError> errors);

// Least squares over the landmarks, all chosen views together. Identity morphs share one set of weights, pulled to zero.
// The mesh must not contain the identity morphs. Returns their weights.
std::vector<double> solve_photos(PhotoSet& set, std::span<const std::size_t> views, const Mesh& mesh,
                                 std::span<const MorphTarget* const> identity, double pull,
                                 const cymcp::Cancellation& cancellation);

struct ContourSample {
    glm::dvec2 pixel{}, normal{};      // On the traced line, then the unit direction leaving the subject.
    bool found{};
    double gap{};                      // Millimetres. Positive where the model is too wide.
    double length{};                   // Millimetres of contour it stands for.
    glm::dvec2 edge{};                 // Pixel of the edge of the model.
    std::uint32_t triangle{};
    glm::vec3 weights{};
};
struct ContourGap {
    std::vector<ContourSample> samples;
    std::size_t missed{};
    double mean{}, mean_size{}, worst{};   // Signed mean, mean of the sizes, and the largest one with its sign.
};
struct ContourOptions {
    double reach = 16;                 // Millimetres searched on each side.
    double spacing = 1;                // Millimetres between two samples.
};
// Distance between a traced line and the closest visible edge of the model, along the normal of the line.
// An edge has the background or a much deeper surface behind it.
// Zone is empty or holds one weight per vertex. Triangles outside it are ignored.
ContourGap measure_contour(const Mesh& mesh, std::span<const ScreenPoint> points, const PhotoProjection& projection,
                           const PhotoContour& contour, std::span<const float> zone, const ContourOptions& options,
                           const cymcp::Cancellation& cancellation);

// Smoothest displacement that brings the model onto the landmarks and the traced contours.
struct PhotoFitOptions {
    double stiffness = .02;            // Larger is smoother and less exact.
    double keep_asymmetry = .45;       // Part of the difference between the two sides that is kept.
    double max_move = 15;              // Millimetres. A larger displacement means a contour on the wrong place.
    int passes = 6;
    int mirror_axis = 0;
    float plane = 0;                   // Of the symmetry, in local metres.
    std::vector<std::string> contours; // Names to follow. Empty follows every one of the chosen photos.
    std::optional<std::vector<std::string>> landmarks;
};
struct PhotoFit {
    struct Row { std::string name; double before{}, after{}; };
    struct View {
        std::string name;
        double landmarks_before{}, landmarks_after{}; // Root mean squares in millimetres.
        std::vector<Row> contours;
    };
    std::vector<glm::vec3> moves;      // One a vertex, in metres.
    std::vector<View> views;
    std::size_t nodes{}, constraints{}, flipped_faces{};
    double spacing_mm{}, max_move_mm{}, mean_move_mm{};
};
// Freedom holds one value a vertex, 0 for the ones that stay. The cameras of the chosen photos are refined.
// zone_of gives the weights of the part a contour is limited to.
PhotoFit fit_photos(PhotoSet& set, std::span<const std::size_t> views, const Mesh& mesh, std::span<const float> freedom,
                    const std::function<std::vector<float>(const std::string&)>& zone_of, const PhotoFitOptions& options,
                    const cymcp::Cancellation& cancellation);

cymcp::Json describe_photos(const PhotoSet& set);
PhotoSet read_photos(const cymcp::Json& data, std::size_t vertices);
// Follow the landmarks when the triangles change.
PhotoSet transfer_photos(const Mesh& before, const Mesh& after, const PhotoSet& set);

} // namespace meshshade
