#pragma once

#include "Broadphase.h"
#include "Contacts.h"
#include "RigidBody.h"
#include <optional>

// The finite-time law uses a certified, stationary box face. The owner
// supplies the material zones and participants; the native contact decides
// which face is loaded. An edge, uncertain manifold or moving obstacle
// keeps the ordinary MK2 response.
struct Mk2PlasticFace {
    glm::dvec3 normal;
    glm::dvec3 center;
    glm::dmat3 basis;
    glm::dvec3 extent;
    unsigned axis;
    double offset;

    static std::optional<Mk2PlasticFace> FromContact(
        const ContactManifold& manifold,const Shape& boundary,const RigidBody& wall) {
        if (manifold.uncertain || manifold.count==0 || boundary.type!=ShapeType::Box)
            return {};
        const auto normal=glm::dvec3(manifold.points[0].normal);
        for (int i=1;i<manifold.count;++i)
            if (glm::dot(normal,glm::dvec3(manifold.points[i].normal))<.999999)
                return {};
        return FromNormal(normal,boundary,wall);
    }

    static std::optional<Mk2PlasticFace> FromNormal(
        glm::dvec3 normal,const Shape& boundary,const RigidBody& wall) {
        const auto rotation=ContactRotation(wall.orientation);
        const auto center=glm::dvec3(wall.position)-rotation*glm::dvec3(boundary.pivotOffset);
        const auto extent=glm::dvec3(boundary.halfExtents);
        for (unsigned i=0;i<3;++i) {
            const double alignment=glm::dot(normal,rotation[i]);
            if (!std::isfinite(alignment) || std::abs(alignment)<.999999) continue;
            const auto direction=std::copysign(1.,alignment)*rotation[i];
            return Mk2PlasticFace{direction,center,rotation,extent,i,
                                  glm::dot(direction,center)+extent[i]};
        }
        return {};
    }

    double Front(const CompoundBox& box,const Shape& owner,const RigidBody& pose,
                 const glm::dmat3& rotation) const {
        const auto location=glm::dvec3(pose.position)+
            rotation*glm::dvec3(box.localCenter-owner.pivotOffset);
        const auto axial=glm::transpose(rotation)*normal;
        return glm::dot(normal,location)-glm::dot(glm::abs(axial),glm::dvec3(box.halfExtents));
    }

    bool ContainsFootprint(const Aabb& bounds) const {
        const auto midpoint=(glm::dvec3(bounds.min)+glm::dvec3(bounds.max))*.5;
        const auto half=(glm::dvec3(bounds.max)-glm::dvec3(bounds.min))*.5;
        for (unsigned i=0;i<3;++i) if (i!=axis) {
            const double projected=glm::dot(basis[i],midpoint-center);
            const double radius=glm::dot(glm::abs(basis[i]),half);
            if (std::abs(projected)+radius>=extent[i]) return false;
        }
        return true;
    }
};
