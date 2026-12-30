#include "CollisionAuthoring.h"
#include "ResourceManager.h"
bool ExtendedCompound(const SceneBodyComponent& b){for(auto& c:b.compoundBoxes)if(c.rotation!=glm::quat(1,0,0,0)||c.type!=ShapeType::Box||!c.assetId.empty())return true;return false;}
bool ResolveBodyCollision(const SceneBodyComponent& b,ResourceManager* resources,Shape& out,std::string& error){
 if(b.shape==SceneShape::Cylinder || b.shape==SceneShape::Capsule) {
    if(!(b.radius>0 && b.halfExtents.y>0 && std::isfinite(b.radius) && std::isfinite(b.halfExtents.y))) {
        error="Set a positive radius and straight half-height.";return false;
    }
    out=b.shape==SceneShape::Cylinder ? Shape::Cylinder(b.radius,b.halfExtents.y) : Shape::Capsule(b.radius,b.halfExtents.y);
    return true;
 }
 if(b.shape==SceneShape::Planar){if(!b.planar||!ValidatePlanar(*b.planar,error)){if(error.empty())error="missing 2D geometry";return false;}out=Shape::Planar(b.planar);return true;}
 auto load=[&](const std::string& id,bool convex)->std::shared_ptr<const CollisionAsset>{if(!resources){error="cooked collision asset "+id+" requires project ResourceManager";return nullptr;}auto a=resources->RequireCollision(id,error);if(a&&a->convex!=convex){error="cooked collision kind does not match authored body";return nullptr;}return a;};
 if(b.shape==SceneShape::ConvexHull||b.shape==SceneShape::TriangleMesh){auto asset=load(b.collisionAsset,b.shape==SceneShape::ConvexHull);if(!asset)return false;out=Shape::Cooked(asset,b.collisionAsset);return true;}
 if(b.shape==SceneShape::Compound){auto children=b.compoundBoxes;for(auto& c:children)if(c.type==ShapeType::ConvexHull){c.asset=load(c.assetId,true);if(!c.asset)return false;}out=Shape::Compound(std::move(children));return true;}
 error="body is not a cooked/compound shape";return false;
}



// Cooked coordinates are already physical metres. Until instance-scale baking
// is provided, rejecting unsupported placement prevents visual/physical mismatch.
bool ValidateCollisionPlacement(const SceneObject& o,std::string& error){
 if(o.body&&(o.body->shape==SceneShape::TriangleMesh||o.body->shape==SceneShape::ConvexHull||o.body->shape==SceneShape::Planar||ExtendedCompound(*o.body))&&o.transform.scale!=glm::vec3(1)){
  error="cooked/mixed collision requires rigid unit-scale placement; bake scale into the source geometry";return false;
 }return true;
}
