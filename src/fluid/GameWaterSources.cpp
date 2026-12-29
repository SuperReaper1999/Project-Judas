#include "GameWater.h"
#include <algorithm>
#include <cmath>
#include <tuple>
#include <stdexcept>

namespace JudasWater {
double Grid::Quantity() const {
    double quantity = 0;
    for (const auto &cell : cells_)
        quantity += cell.water + cell.displaced;
    return quantity;
}
bool Grid::MatchesFace(const Grid& right,int axis) const {
    if(axis!=0 && axis!=2)return false;
    const auto& a=settings_;
    const auto& b=right.settings_;
    glm::vec3 offset(0);
    offset[axis]=a.cellSize*a.cells[axis];
    return !cells_.empty() && !right.cells_.empty() && a.cells.y==b.cells.y &&
        a.cells[2-axis]==b.cells[2-axis] && a.cellSize==b.cellSize && a.density==b.density &&
        a.gravity==b.gravity && glm::length(a.gravity)>0 &&
        glm::length(glm::mat3_cast(a.rotation)[0]-glm::mat3_cast(b.rotation)[0])<1e-5f &&
        glm::length(glm::mat3_cast(a.rotation)[1]-glm::mat3_cast(b.rotation)[1])<1e-5f &&
        glm::distance(ToWorld(offset),b.origin)<=1e-4f*a.cellSize;
}

double Grid::ExchangePositiveX(Grid& right,float dt){
    const double before=netTransfer_;
    ExchangeNetwork({{this,&right,0}},dt);
    return before-netTransfer_;
}

void Grid::ExchangeNetwork(std::vector<Link> links,float dt){
    if(!(dt>0 && dt<=.1f) || links.empty() || links.size()>16)return;
    for(size_t i=0;i<links.size();++i){
        const auto [a,b,axis]=links[i];
        if(!a || !b || a==b || !a->MatchesFace(*b,axis))return;
        for(size_t j=0;j<i;++j)
            if(links[j].axis==axis && (links[j].low==a || links[j].high==b))return;
    }
    // Spatial order fixes floating-point accumulation and face entrainment
    // order independently of scene IDs and authored connection order.
    std::sort(links.begin(),links.end(),[](const Link& a,const Link& b){
        const auto& p=a.low->settings_.origin;
        const auto& q=b.low->settings_.origin;
        return std::tie(a.axis,p.x,p.y,p.z)<std::tie(b.axis,q.x,q.y,q.z);
    });
    struct Spill {Grid *from,*to; int i,j; double amount; glm::vec3 velocity;};
    std::vector<Spill> pending;
    for(auto [low,high,axis]:links){
        if(!low->gravity_.empty() || !high->gravity_.empty())continue;
        const auto& s=low->settings_;
        const double h=s.cellSize, volume=h*h*h;
        for(int k=0;k<s.cells[2-axis];++k){
            auto boundary=[&](Grid* grid,int y){
                int end=grid==low?s.cells[axis]-1:0;
                return axis==0?grid->Index(end,y,k):grid->Index(k,y,end);
            };
            // A resolved solid closes this entire vertical strip.
            bool blocked=false;
            double head=0;
            for(int y=0;y<s.cells.y;++y){
                const auto& a=low->cells_[boundary(low,y)];
                const auto& b=high->cells_[boundary(high,y)];
                blocked|=a.capacity<volume*.999999 || b.capacity<volume*.999999 ||
                         a.displaced>volume*1e-9 || b.displaced>volume*1e-9;
                head+=(a.water-b.water)/(h*h);
            }
            if(blocked || std::abs(head)<h*1e-7)continue;
            auto* donor=head>0?low:high;
            auto* receiver=head>0?high:low;
            const double sign=head>0?1.:-1.;
            const double speed=std::sqrt(2*glm::length(s.gravity)*std::abs(head));
            for(int y=0;y<s.cells.y;++y){
                const int i=boundary(donor,y),j=boundary(receiver,y);
                const auto& a=donor->cells_[i];
                const auto& b=receiver->cells_[j];
                if(a.water<=b.water || b.air<0 || !receiver->air_[b.air].atmosphere)continue;
                auto incoming=donor->velocity_[i];
                const double jet=std::clamp(speed+sign*incoming[axis],0.,.45*h/dt);
                // At most two incident horizontal faces per voxel (dimensions
                // >=2, one peer per face). Reserve at most half the original
                // donor inventory and receiver space per face. No relaying.
                const double q=std::min({.5*(a.water-b.water),.5*(b.capacity-b.water),
                                         jet*dt/h*(a.water-b.water)});
                if(q<=0)continue;
                incoming[axis]=float(sign*jet);
                pending.push_back({donor,receiver,i,j,q,incoming});
            }
        }
    }
    if(pending.empty())return;
    std::vector<Grid*> changed;
    for(const auto& p:pending){
        auto& receiver=*p.to;
        auto& b=receiver.cells_[p.j];
        p.from->cells_[p.i].water-=p.amount;
        b.water+=p.amount;
        p.from->netTransfer_-=p.amount;
        receiver.netTransfer_+=p.amount;
        for(int k:receiver.incident_[p.j]){
            auto& face=receiver.faces_[k];
            if(face.open<=0)continue;
            auto& other=receiver.cells_[face.a==p.j?face.b:face.a];
            face.velocity=glm::mix(face.velocity,p.velocity[face.axis],float(p.amount/(b.water+other.water)));
        }
        for(auto* grid:{p.from,p.to})
            if(std::find(changed.begin(),changed.end(),grid)==changed.end())changed.push_back(grid);
    }
    for(auto* grid:changed){
        grid->UpdateHeights();
        grid->ClassifyAir();
        grid->UpdateVelocity();
        grid->stats_.water=grid->Quantity();
    }
}

// A finite coastal reservoir. Only the selected outside column exchanges
// mass, with the same water and atmospheric ledgers as explicit sources.
void Grid::ExchangeSea(int edge,float level,float dt){
    if(edge<0 || edge>3 || !(dt>0 && dt<=.1f) || !std::isfinite(level) || cells_.empty())return;
    UpdateHeights();
    ClassifyAir();
    airInitialized_=true;
    const auto n=settings_.cells;
    const float h=settings_.cellSize;
    const double relaxation=1.-std::exp(-4.*dt);
    for(int k=0;k<(edge<2?n.x:n.z);++k)for(int y=0;y<n.y;++y){
        int x=edge<2?k:(edge==2?0:n.x-1);
        int z=edge>=2?k:(edge==0?0:n.z-1);
        const int i=Index(x,y,z);
        auto& cell=cells_[i];
        const double target=cell.capacity*glm::clamp(level/h-y,0.f,1.f);
        const double delta=(target-cell.water)*relaxation;
        if(delta==0)continue;
        bool vented=cell.air>=0 && air_[cell.air].atmosphere;
        // Small surface deficits do not own an air pocket. A dry upward
        // face into atmospheric gas still vents them. Never bypass a lid
        // or a resolved pocket with its own pressure.
        if(cell.air<0 && delta>0){
            for(int f:incident_[i]){
                const auto& face=faces_[f];
                if(face.a!=i || face.axis!=1 || DryArea(f)<=.5f)continue;
                int above=cells_[face.b].air;
                vented=above>=0 && air_[above].atmosphere;
                break;
            }
        }
        if(delta>0 && !vented)continue;
        if(delta>0)addedQuantity_+=delta;
        else removedQuantity_-=delta;
        cell.water+=delta;
        if(vented){
            const double gas=std::min(cell.airMass,1.2*delta);
            cell.airMass-=gas;
            exteriorAirMass_+=gas;
        }
    }
    UpdateHeights();
}

double Grid::ChangeWater(glm::vec3 world, float radius, double quantity, JobSystem *jobs) {
    if (cells_.empty() || !std::isfinite(glm::dot(world, world)) || !std::isfinite(radius) ||
        radius <= 0 || !std::isfinite(quantity))
        throw std::invalid_argument(
            "water sources require an initialized grid, finite point/quantity and positive radius");
    if (quantity == 0)
        return 0;
    if (!airInitialized_) {
        UpdateHeights();
        ClassifyAir();
        airInitialized_ = true;
    }
    const auto p = glm::dvec3(ToLocal(world));
    const double r = radius, h = settings_.cellSize;
    const auto dimensions = glm::dvec3(settings_.cells);
    if (glm::any(glm::lessThan(p + r, glm::dvec3(0))) ||
        glm::any(glm::greaterThanEqual(p - r, dimensions * h)))
        return 0;
    const auto lo = glm::ivec3(glm::floor(glm::clamp((p - r) / h, glm::dvec3(0), dimensions - 1.)));
    const auto hi = glm::ivec3(glm::floor(glm::clamp((p + r) / h, glm::dvec3(0), dimensions - 1.)));
    double remaining = std::abs(quantity), accepted = 0;
    for (int z = lo.z; z <= hi.z; ++z)
        for (int y = lo.y; y <= hi.y; ++y)
            for (int x = lo.x; x <= hi.x; ++x) {
                const int i = Index(x, y, z);
                if (glm::length(glm::dvec3(Center(i)) - p) > r)
                    continue;
                auto &cell = cells_[i];
                const bool atmosphere = cell.air >= 0 && air_[cell.air].atmosphere;
                const double capacity =
                    quantity > 0
                        ? (atmosphere ? std::max(0., double(cell.capacity) - cell.water) : 0)
                        : cell.water;
                const double amount = std::min(remaining, capacity);
                if (quantity > 0) {
                    cell.water += amount;
                    const double gas = std::min(cell.airMass, 1.2 * amount);
                    cell.airMass -= gas;
                    exteriorAirMass_ += gas;
                } else {
                    cell.water -= amount;
                    if (atmosphere) {
                        cell.airMass += 1.2 * amount;
                        exteriorAirMass_ -= 1.2 * amount;
                    }
                }
                accepted += amount;
                remaining -= amount;
            }
    if (quantity > 0)
        addedQuantity_ += accepted;
    else
        removedQuantity_ += accepted;
    UpdateFields(jobs, Fields::HeightOnly);
    ClassifyAir();
    return quantity > 0 ? accepted : -accepted;
}
} // namespace JudasWater
