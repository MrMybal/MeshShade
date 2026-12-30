// SPDX-License-Identifier: GPL-3.0-or-later
#include "meshshade/plan.hpp"
#include "meshshade/facility.hpp"
#include "meshshade/bim.hpp"
#include "meshshade/session.hpp"

#include <algorithm>
#include <cmath>
#include <numbers>
#include <set>

namespace meshshade {
namespace {
using cymcp::Error;
using cymcp::Json;

void require(bool ok, const char* message) {
    if (!ok) throw Error("InvalidPlan", message);
}

double metres(const Json& value, double minimum = -100000, double maximum = 100000) {
    require(value.is_number(), "Expected a number in the freight plan");
    const double n = value.get<double>();
    require(std::isfinite(n) && n >= minimum && n <= maximum, "Plan measurement out of range");
    return n;
}

const Json& list(const Json& value, unsigned size) {
    require(value.is_array() && value.size() == size, "Unexpected number of plan elements or coordinates");
    return value;
}

glm::dvec3 point(const Json& value) {
    list(value, 3);
    return {metres(value[0]), metres(value[1]), metres(value[2])};
}

glm::dvec3 rotate(double degrees, glm::dvec3 v) {
    const auto angle = degrees * std::numbers::pi / 180.;
    const auto c = std::cos(angle), s = std::sin(angle);
    return {c * v.x - s * v.y, s * v.x + c * v.y, v.z};
}

Json xyz(glm::dvec3 v) { return Json::array({v.x, v.y, v.z}); }

Json aperture(const Plan& p) {
    return {{"id", 1}, {"offset", p.left()}, {"width", p.width}, {"sill", p.sill}, {"height", p.head - p.sill}};
}

void rebuild(Object& wall, const Plan& p) {
    Json design = *wall.design;
    design["openings"][0].update(aperture(p));
    wall.mesh = wall_mesh(wall.dimensions, design.at("openings"));
    wall.design = std::make_shared<const Json>(std::move(design));
}

} // namespace

glm::dvec3 Plan::world(double x, double y, double z) const {
    return start + rotate(yaw, {x, y, z});
}

// For a straight, perpendicular traverse the swept box has a constant XZ
// section through the entire wall. Contact counts as a conflict.
bool Plan::clear() const {
    return left_gap() > tolerance && right_gap() > tolerance &&
           bottom - sill > tolerance && head - top > tolerance;
}

double Plan::missing_width() const {
    return std::max(0., -left_gap()) + std::max(0., -right_gap());
}

glm::dvec3 Plan::first_contact() const {
    const double face = from < to ? -.5 * thickness : .5 * thickness;
    const double x = left_gap() <= tolerance ? track - half_width : right_gap() <= tolerance ? track + half_width : track;
    const double z = head - top <= tolerance ? std::max(head, bottom) : bottom;
    return world(x, face, z);
}

Json Plan::report(std::uint64_t revision) const {
    Json result{{"revision", revision}, {"unit", "m"}, {"coverage", "host_opening_only"},
                {"frame", frame}, {"level", level}, {"wall", wall}, {"wall_object", object},
                {"route", route}, {"load", load}, {"opening", opening}, {"bim_opening", 1},
                {"offset", left()}, {"width", width}, {"required_width", 2 * half_width},
                {"left_gap", left_gap()}, {"right_gap", right_gap()}, {"bottom_gap", bottom - sill},
                {"top_gap", head - top}, {"missing_width", missing_width()},
                {"tolerance", tolerance}, {"clear", clear()}, {"state", clear() ? "clear" : "conflict"},
                {"threshold_world", xyz(world(centre, 0, sill))}};
    if (!clear()) {
        result["first_contact_world"] = xyz(first_contact());
        result["code"] = "opening.clearance";
        result["severity"] = "error";
        result["obstacles"] = Json::array({wall, opening});
    }
    return result;
}

std::shared_ptr<const Plan> read_plan(Json definition, std::uint64_t object) try {
    auto p = std::make_shared<Plan>();
    require(definition.at("schema") == "meshshade.plan" && definition.at("version") == 1 &&
            definition.at("unit") == "m" && definition.at("up") == "Z", "Expected meshshade.plan v1 in metres, Z up");
    p->object = object;
    std::set<std::string> ids;
    const auto read = [&](const char* collection, std::string& id) -> const Json& {
        const auto& item = list(definition.at(collection), 1)[0];
        id = item.at("id").get<std::string>();
        require(!id.empty() && id.size() <= 128 && id.find('\0') == std::string::npos && ids.insert(id).second,
                "Plan IDs must be unique non-empty strings");
        return item;
    };
    const auto& frame = read("frames", p->frame);
    const auto& level = read("levels", p->level);
    const auto& wall = read("walls", p->wall);
    const auto& door = read("openings", p->opening);
    const auto& load = read("loads", p->load);
    const auto& route = read("routes", p->route);
    require(level.at("frame") == p->frame && wall.at("level") == p->level && door.at("host") == p->wall &&
            route.at("load") == p->load && route.at("via_opening") == p->opening && route.at("frame") == p->frame,
            "Broken freight plan reference");
    require(route.at("mode") == "freight" && route.at("yaw_deg") == 0,
            "This plan requires a transverse freight load aligned with local X");
    p->yaw = metres(frame.at("yaw_deg"), -36000, 36000);
    const auto& a = list(wall.at("start_xy"), 2);
    const auto& b = list(wall.at("end_xy"), 2);
    const double x = metres(a[0]), y = metres(a[1]), z = metres(level.at("elevation"));
    p->start = point(frame.at("origin")) + rotate(p->yaw, {x, y, z});
    p->length = metres(b[0]) - x;
    require(metres(b[1]) == y && p->length >= .001 && p->length <= 10000, "Wall must run along positive local X");
    p->thickness = metres(wall.at("thickness"), .001, 10000);
    p->height = metres(wall.at("height"), .001, 10000);
    p->width = metres(door.at("width"), .001, p->length);
    p->centre = metres(door.at("center_from_start"), 0, p->length);
    p->sill = metres(door.at("sill"), 0, p->height);
    p->head = p->sill + metres(door.at("height"), .001, p->height);
    require(p->left() >= 0 && p->right() <= p->length && p->head <= p->height, "Opening outside its wall");

    const auto& size = list(load.at("size_xy"), 2);
    const auto& half = list(load.at("clearance_half_xy"), 2);
    p->half_width = metres(half[0], metres(size[0], .001) * .5);
    p->half_depth = metres(half[1], metres(size[1], .001) * .5);
    const auto& span = list(load.at("clearance_z"), 2);
    p->bottom = metres(span[0], 0);
    p->top = metres(span[1], p->bottom + .001);
    require(p->bottom < p->height, "The load must cross the wall below its crown");
    const auto& points = list(route.at("points"), 2);
    const auto first = point(points[0]), last = point(points[1]);
    p->track = first.x - x;
    p->from = first.y - y;
    p->to = last.y - y;
    const double reach = p->thickness * .5 + p->half_depth;
    require(first.x == last.x && first.z == z && last.z == z &&
            std::min(p->from, p->to) <= -reach && std::max(p->from, p->to) >= reach &&
            p->track >= p->half_width && p->track + p->half_width <= p->length,
            "Expected a level straight lane crossing the full thickness of the host wall");
    p->definition = std::move(definition);
    return p;
} catch (const Json::exception&) {
    throw Error("InvalidPlan", "Missing or malformed freight plan field");
}

void create_plan(Scene& scene, const Json& definition, std::uint64_t object) {
    if (scene.plan) throw Error("PlanExists", "This scene already has a freight crossing");
    auto plan = read_plan(definition, object);
    const auto& p = *plan;
    Object wall;
    wall.id = object;
    wall.name = p.level + " / " + p.wall;
    wall.source = "bim";
    wall.dimensions = glm::vec3(p.length, p.thickness, p.height);
    wall.position = p.world(p.length * .5, 0, p.height * .5);
    wall.rotation.z = static_cast<float>(p.yaw);
    wall.material.color = {.75f, .72f, .64f};
    Json opening{{"name", p.opening}, {"ifc_uuid", cymcp::random_token(16)}};
    Json design{{"class", "IfcWall"}, {"axis", "x"}, {"parametric", true}, {"ifc_uuid", cymcp::random_token(16)},
                {"storey", {{"name", p.level}, {"elevation", p.start.z}}}, {"openings", Json::array({opening})}};
    wall.design = std::make_shared<const Json>(std::move(design));
    rebuild(wall, p);
    scene.objects.push_back(std::move(wall));
    scene.selected = object;
    scene.plan = std::move(plan);
}

void edit_plan(Scene& scene, const Json& changes) {
    if (!scene.plan) throw Error("NoPlan", "Create a freight plan before editing an opening");
    if (scene.plan->facility) return change_facility(scene, changes);
    auto definition = scene.plan->definition;
    auto& door = definition.at("openings")[0];
    require(changes.is_array() && !changes.empty(), "Expected opening changes");
    for (const auto& change : changes) {
        require(change.is_object() && change.value("id", Json()) == scene.plan->opening && change.size() > 1,
                "Expected a change to the named opening");
        for (const auto& [key, value] : change.items()) {
            if (key == "id") continue;
            require(key == "width" || key == "center_from_start" || key == "sill" || key == "height",
                    "Unsupported opening parameter");
            door[key] = value;
        }
    }
    auto plan = read_plan(std::move(definition), scene.plan->object);
    auto wall = std::ranges::find(scene.objects, plan->object, &Object::id);
    if (wall == scene.objects.end()) throw Error("InvalidPlan", "Missing plan wall");
    rebuild(*wall, *plan);
    scene.plan = std::move(plan);
}

void check_plan_binding(const Scene& scene, const Scene* previous) {
    if (!scene.plan) return;
    if (scene.plan->facility) return check_facility(scene, previous);
    const auto& p = *scene.plan;
    const auto wall = std::ranges::find(scene.objects, p.object, &Object::id);
    const auto refused = [] { throw Error("PlanOwner", "Edit the linked freight opening in Architecture / Pre-design"); };
    if (wall == scene.objects.end() || wall->source != "bim" || !wall->design || wall->array_count != 1 ||
        wall->scale != glm::vec3(1) || wall->rotation != glm::vec3(0, 0, static_cast<float>(p.yaw)) ||
        wall->dimensions != glm::vec3(p.length, p.thickness, p.height) ||
        wall->position != glm::vec3(p.world(p.length * .5, 0, p.height * .5))) refused();
    if (previous && previous->plan == scene.plan) {
        const auto old = std::ranges::find(previous->objects, p.object, &Object::id);
        if (old == previous->objects.end() || old->mesh != wall->mesh || old->design != wall->design) refused();
        return;
    }
    const auto& design = *wall->design;
    const auto& openings = design.at("openings");
    if (design.at("class") != "IfcWall" || design.at("parametric") != true || design.at("axis") != "x" ||
        design.at("storey").at("name") != p.level || design.at("storey").at("elevation") != p.start.z ||
        !openings.is_array() || openings.size() != 1) refused();
    const auto expected = aperture(p);
    for (const auto& [key, value] : expected.items()) if (openings[0].at(key) != value) refused();
    // Reject a project whose cached solid disagrees with its clearance calculation.
    if (!previous) {
        const auto mesh = wall_mesh(wall->dimensions, openings);
        if (mesh->indices != wall->mesh->indices || !std::ranges::equal(mesh->vertices, wall->mesh->vertices,
                [](const Vertex& a, const Vertex& b) { return a.position == b.position; })) refused();
    }
}

} // namespace meshshade
