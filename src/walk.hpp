// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include "vulkan_viewport.hpp"
#include <deque>
#include <map>
#include <set>
#include <string>
#include <vector>

namespace meshshade {

struct WalkLayers;
struct WalkTopology;
// The visit consumes committed scene snapshots. Walking never enters the undo stack.
struct Walk {
    using XY = glm::dvec2;
    struct Landing { XY xy; double z; std::string region; };
    struct Place { Landing at; std::string name, zone, kind; double yaw; bool area; bool active=true; };
    struct Lift {
        std::string name, zone;
        std::vector<Landing> stops;
        double rest;
        bool enabled=true;
        double speed=1;
        std::set<double> closed;
        bool serves(double z) const { return enabled && !closed.contains(z); }
        int find(const std::string& region) const;
    };
    struct Part { glm::vec3 center; float radius; int lift; float base; bool detail; bool hidden=false; };
    struct Ride { int lift = -1, stop = -1; double elapsed{}, seconds{}; };
    struct Leg { int lift = -1, stop = -1; };
    struct Map {
        int w{}, h{};
        double scale{};
        XY origin{};
        std::map<double,std::vector<unsigned char>> levels;
        int cell(XY p) const;
        XY center(int i) const;
        bool open(int i, double z) const;
        bool clear(XY a, XY b, double z) const;
        std::deque<XY> route(XY a, XY b, double z);
        void invalidate(double z);
    private:
        // Grow a reverse breadth-first tree lazily. Reuse it for deviations on the same deck.
        std::vector<signed char> parent;
        std::vector<int> queue;
        std::size_t next{};
        double floor{};
    } map;

    Scene scene;
    std::vector<Part> parts;
    std::vector<Place> places;
    std::vector<Lift> lifts;
    std::vector<std::string> zones, kinds;
    std::string name, source, status;
    Landing start, here;
    double start_yaw{}, yaw{}, pitch{}, altitude{};
    static constexpr double eyes = 1.68;
    Ride ride;
    Leg leg;
    int target = -1, rides{}, collisions{};
    bool following{}, arrived{}, picker{}, hud = true, exit{}, focus_search{};
    std::deque<XY> path;
    struct Section { Landing from, to; Leg transfer; std::deque<XY> points; };
    std::deque<Section> future;
    std::vector<std::pair<Landing,Landing>> interrupted;
    std::shared_ptr<WalkLayers> layers;
    std::shared_ptr<const WalkLayout> layout;
    bool furnishing=false,layout_edit=false,wall_edit=false;
    bool building_panel=false, shaft_tab=false;
    std::string structure_key;
    char structure_name[128]{};
    void levels_panel(float width,float height);
    struct PlanEdit {
        bool walls=false,hull=false;
        int fineIndex=0,fineWidth=10,fineLength=240;
        int widthUm=100,lengthUm=120000,widthNm=100;
        double lengthMicrons=120000.,widthPm=100.,lengthNm=120000000.;
        double widthFm=100.,lengthPm=120000000000.;
        double widthAm=100.,lengthFm=120000000000000.;
        double widthZm=100.,lengthAm=1.2e17;
        double widthYm=100.,lengthZm=1.2e20;
        double widthRm=100.,lengthYm=1.2e23;
        double widthQm=100.,lengthRm=1.2e26;
        unsigned qmPower=0;
        double subWidthQm=.1,subLengthQm=1.2e29;
        bool shaping=false,sculptDrag=false;
        struct SculptView {
            bool show=false,drag=false,wire=true,through=false;
            int vertex=0,axis=0;
            double azimuth=-.38,elevation=.32,zoom=1.,step=.1;
            XY pan{},mouse{};
            glm::dvec3 focus{},trial{},origin{};
            std::shared_ptr<const WalkTopology> original;
            int mode=0,face=-1,part=0,slot=0,points[3]={-1,-1,-1};
            std::weak_ptr<const WalkLayout> inspected;
            cymcp::Json audit;
            int issue=0,filter=0;
            bool frameIssue=false;
            glm::dvec3 position{};
        } sculpture;
        int curve=0,knot=1;
        XY sculptPoint{};
        std::string selection;
        int aperture=0,handle=0;
        char filter[80]{};
        std::string level;
        XY center{},drag{};
        int ring=0,vertex=0;
        double scale=0;
        bool drawing=false,moving=false,access=true;
        std::vector<XY> points;
    } outline;
    void contour_panel(float width,float height);
    cymcp::Json structure_report() const;
    cymcp::Json check_hull(const std::string& module={}) const;
    cymcp::Json check_seal() const;
    const std::vector<glm::dvec3>& seal_nodes() const;
    bool slab_at(XY point,double z,bool platform=false) const;
    bool wall_at(XY point,double z) const;
    int category=0;
    char query[96]{};
    std::string chosen;
    std::vector<std::pair<double,std::string>> nearby_items;
    void layout_panel(float width,float height);
    std::string pick(double x,double y,double aspect) const;
    bool blocked{}, resume{}, stranded{};
    std::string sync_note;
    struct Door { std::string id,name; glm::dvec3 centre; double width; bool open; };
    std::vector<Door> doors;
    int door_index=-1;
    cymcp::Json edit;
    std::string edit_error;
    int history{};
    std::uint64_t synced_revision=UINT64_MAX;
    void synchronize(const Scene& source);
    cymcp::Json sync_report() const;
    double meters{}, walked{};
    char search[128]{};
    int zone{}, kind{};
    std::size_t route_version{}, drawn_version{};

    explicit Walk(const std::filesystem::path& file);
    void reset();
    void cancel();
    void jump(int index);
    void guide(int index, bool follow);
    int nearby() const;
    bool board(int index, int stop);
    void tick(double dt, XY movement = {}, bool fast = false);
    ViewCamera camera(float aspect);
    ViewCamera display(double dt);
    cymcp::Json report() const;
    cymcp::Json verify();
private:
    Leg next_leg(const Landing& end) const;
    void itinerary(const Landing& end);
    bool safe_position(Landing& p) const;
    void read_layers(const cymcp::Json&, std::istream&);
    void refresh();
    void trail();
    void light_floor();
    bool sky{};
    std::vector<glm::vec4> lighting;
    XY light_center{}, last_route{};
    double light_level{};
};
} // namespace meshshade
