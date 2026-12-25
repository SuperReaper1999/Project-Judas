#include "GameWater.h"
#include <algorithm>
#include <cmath>
#include <stdexcept>

namespace JudasWater {
double Grid::Quantity() const {
    double quantity = 0;
    for (const auto &cell : cells_)
        quantity += cell.water + cell.displaced;
    return quantity;
}
bool Grid::MatchesPositiveX(const Grid& right) const {
    const auto& a=settings_;
    const auto& b=right.settings_;
    return !cells_.empty() && !right.cells_.empty() && a.cells.y==b.cells.y &&
        a.cells.z==b.cells.z && a.cellSize==b.cellSize && a.density==b.density &&
        a.gravity==b.gravity && glm::length(a.gravity)>0 &&
        glm::length(glm::mat3_cast(a.rotation)[0]-glm::mat3_cast(b.rotation)[0])<1e-5f &&
        glm::length(glm::mat3_cast(a.rotation)[1]-glm::mat3_cast(b.rotation)[1])<1e-5f &&
        glm::distance(ToWorld({a.cellSize*a.cells.x,0,0}),b.origin)<=1e-4f*a.cellSize;
}

// A vented, dissipative spill connection. Each pair of boundary voxels
// participates once. Interior pressure projection stays local to each tank.
double Grid::ExchangePositiveX(Grid& right,float dt){
    if(!(dt>0 && dt<=.1f) || !MatchesPositiveX(right) ||
       !gravity_.empty() || !right.gravity_.empty())return 0;
    const auto n=settings_.cells;
    const double h=settings_.cellSize, volume=h*h*h;
    const double g=glm::length(settings_.gravity);
    double net=0;
    bool changed=false;
    for(int z=0;z<n.z;++z){
        // No sub-cell apertures or pressurised conduits. Fail closed on
        // obstructed columns, including solids above the current waterline.
        bool blocked=false;
        double head=0;
        for(int y=0;y<n.y;++y){
            auto& a=cells_[Index(n.x-1,y,z)];
            auto& b=right.cells_[right.Index(0,y,z)];
            blocked|=a.capacity<volume*.999999 || b.capacity<volume*.999999 ||
                     a.displaced>volume*1e-9 || b.displaced>volume*1e-9;
            head+=(a.water-b.water)/(h*h);
        }
        if(blocked || std::abs(head)<h*1e-7)continue;
        const bool forward=head>0;
        auto& donor=forward?*this:right;
        auto& receiver=forward?right:*this;
        const double sign=forward?1.:-1.;
        const double speed=std::sqrt(2*g*std::abs(head));
        for(int y=0;y<n.y;++y){
            const int i=donor.Index(forward?n.x-1:0,y,z);
            const int j=receiver.Index(forward?0:n.x-1,y,z);
            auto& a=donor.cells_[i];
            auto& b=receiver.cells_[j];
            if(a.water<=b.water || b.air<0 || !receiver.air_[b.air].atmosphere)continue;
            auto incoming=donor.velocity_[i];
            const double jet=std::clamp(speed+sign*incoming.x,0.,.45*h/dt);
            const double q=std::min({.5*(a.water-b.water),b.capacity-b.water,
                                     jet*dt/h*(a.water-b.water)});
            if(q<=0)continue;
            a.water-=q;
            b.water+=q;
            net+=sign*q;
            changed=true;
            // Entrain velocity on open faces only. Mixed face velocities
            // are saved by the existing staggered solver and projected next tick.
            incoming.x=float(sign*jet);
            for(int k:receiver.incident_[j]){
                auto& face=receiver.faces_[k];
                if(face.open<=0)continue;
                auto& neighbour=receiver.cells_[face.a==j?face.b:face.a];
                face.velocity=glm::mix(face.velocity,incoming[face.axis],float(q/(b.water+neighbour.water)));
            }
        }
    }
    if(changed){
        netTransfer_-=net;
        right.netTransfer_+=net;
        for(Grid* grid:{this,&right}){
            grid->UpdateHeights();
            grid->ClassifyAir();
            grid->UpdateVelocity();
            grid->stats_.water=grid->Quantity();
        }
    }
    return net;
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

double Grid::ChangeWater(glm::vec3 world, float radius, double quantity) {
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
    UpdateHeights();
    ClassifyAir();
    return quantity > 0 ? accepted : -accepted;
}
} // namespace JudasWater
