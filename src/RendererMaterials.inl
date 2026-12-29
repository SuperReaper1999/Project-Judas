// Included by Renderer.cpp. All GL operations stay in Renderer ownership.
#include <string_view>
#include "SceneFingerprint.h"
TextureHandle Renderer::ColourTexture(TextureHandle source){
 if(!ValidTexture(source))return source;
 const auto& t=m_textures[source.id];
 // Modern camera targets already store linear radiance. Legacy display targets
 // remain live raw images; immutable asset colour views must not freeze them.
 if(t.srgb||t.sceneLinear||t.renderTarget)return source;
 if(ValidTexture(t.colourView))return t.colourView;
#if !defined(__ANDROID__) && !defined(__EMSCRIPTEN__)
 // Keep the first colour use on the device. Only the base bytes are shared
 // with the linear texture: the sRGB mip chain must be filtered independently.
 const bool vk=JudasVulkan::Active();
 if(t.storage==TextureStorage::Rgba8 && t.width>0 && t.height>0 && glTexStorage2D &&
    (vk || (m_capabilities.modernTier && glCopyImageSubData))){
  GpuTexture colour;
  colour.alive=colour.srgb=true;
  colour.width=t.width;
  colour.height=t.height;
  unsigned levels=0;
  for(int w=t.width,h=t.height;;w=std::max(1,w/2),h=std::max(1,h/2)){
   ++levels;
   colour.uploadedBytes+=size_t(w)*h*4;
   if(w==1 && h==1)break;
  }
  glGenTextures(1,&colour.textureId);
  glBindTexture(GL_TEXTURE_2D,colour.textureId);
  glTexStorage2D(GL_TEXTURE_2D,levels,GL_SRGB8_ALPHA8,t.width,t.height);
  bool copied=false;
#ifdef JUDAS_VULKAN
  if(vk)copied=JudasVulkan::CopyColourBase(t.textureId,colour.textureId);
  else
#endif
  {
   glCopyImageSubData(t.textureId,GL_TEXTURE_2D,0,0,0,0,
                      colour.textureId,GL_TEXTURE_2D,0,0,0,0,t.width,t.height,1);
   copied=true;
  }
  if(copied){
   glGenerateMipmap(GL_TEXTURE_2D);
   glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_MIN_FILTER,GL_LINEAR_MIPMAP_LINEAR);
   glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_MAG_FILTER,GL_LINEAR);
   glBindTexture(GL_TEXTURE_2D,0);
   const auto bytes=colour.uploadedBytes;
   auto view=InstallTexture(std::move(colour));
   m_textures[source.id].colourView=view;
   TraceResourceOperation(ResourceTracePoint::TextureCreated,view.id,bytes);
   return view;
  }
  glDeleteTextures(1,&colour.textureId);
 }
#endif
 // GL 3.3 has no texture views: reuse decoded texel bytes once, on the owner
 // thread, then cache a role-correct sRGB upload. No asset decoding here.
 TextureData data;
#if !defined(__ANDROID__) && !defined(__EMSCRIPTEN__)
 if(t.storage!=TextureStorage::Rgba8){data.width=t.width;data.height=t.height;data.storage=t.storage;glBindTexture(GL_TEXTURE_2D,t.textureId);for(unsigned i=0;i<t.mipCount;++i){GLint size=0,w=0,h=0;glGetTexLevelParameteriv(GL_TEXTURE_2D,GLint(i),GL_TEXTURE_COMPRESSED_IMAGE_SIZE,&size);glGetTexLevelParameteriv(GL_TEXTURE_2D,GLint(i),GL_TEXTURE_WIDTH,&w);glGetTexLevelParameteriv(GL_TEXTURE_2D,GLint(i),GL_TEXTURE_HEIGHT,&h);if(size<=0)return source;TextureMip level{w,h,{}};level.bytes.resize(size_t(size));glGetCompressedTexImage(GL_TEXTURE_2D,GLint(i),level.bytes.data());data.levels.push_back(std::move(level));}}
 else
#endif
 if(!ReadTextureForDiagnostics(source,data))return source;
 auto view=CreateTexture(data,true);m_textures[source.id].colourView=view;return view;
}
GLint Renderer::MaterialUniform(const char* name,bool solid){
 auto& uniforms=m_materialUniforms[solid];
 auto it=uniforms.find(std::string_view(name));
 if(it!=uniforms.end())return it->second;
 auto location=glGetUniformLocation(ColourProgram(solid),name);
 uniforms.emplace(name,location);
 return location;
}
// Immutable embedded image storage is shared; sampler and material overrides
// remain per material. Only live owners retain entries, so unloading releases
// the GPU allocation and no historical image cache accumulates.
std::pair<TextureHandle,std::string> Renderer::AcquireMaterialImage(const TextureData& image,bool srgb){
 auto digest=[](const auto& bytes){return SceneFingerprintSha256(std::string_view(reinterpret_cast<const char*>(bytes.data()),bytes.size()));};
 std::string key=std::to_string(image.width)+":"+std::to_string(image.height)+":"+std::to_string(unsigned(image.storage))+":"+std::to_string(srgb)+":"+digest(image.pixels);
 for(const auto& level:image.levels)key+=":"+std::to_string(level.width)+":"+std::to_string(level.height)+":"+digest(level.bytes);
 key=SceneFingerprintSha256(key);
 auto found=m_materialImages.find(key);
 if(found!=m_materialImages.end()&&ValidTexture(found->second.texture)){++found->second.users;return {found->second.texture,key};}
 auto texture=CreateTexture(image,srgb);if(!texture.IsValid())return {};
 m_materialImages[key]={texture,1};return {texture,key};
}
void Renderer::ReleaseMaterialImage(TextureHandle texture,const std::string& key){
 if(key.empty()){DestroyTexture(texture);return;}
 auto found=m_materialImages.find(key);
 if(found==m_materialImages.end()||found->second.texture.id!=texture.id||found->second.texture.generation!=texture.generation)return;
 if(--found->second.users==0){DestroyTexture(texture);m_materialImages.erase(found);}
}
MaterialHandle Renderer::CreateMaterial(const MaterialDefinition& definition){
#if !defined(__ANDROID__) && !defined(__EMSCRIPTEN__)
    PrepareReliefProgram(definition);
#endif
 std::string error;if(!ValidateMaterial(definition,error))return {};
 GpuMaterial m;m.alive=true;m.definition=MaterialSettings(definition);
 ResolveMaterialWetness(m.definition);
 for(size_t i=0;i<6;++i){const auto& image=definition.maps[i];if(image.embedded.HasImage()){auto acquired=AcquireMaterialImage(image.embedded,(i==0||i==4)&&definition.model!=MaterialModel::Legacy);m.textures[i]=acquired.first;m.imageKeys[i]=std::move(acquired.second);glGenSamplers(1,&m.samplers[i]);auto& s=image.sampler;glSamplerParameteri(m.samplers[i],GL_TEXTURE_WRAP_S,s.wrapS);glSamplerParameteri(m.samplers[i],GL_TEXTURE_WRAP_T,s.wrapT);glSamplerParameteri(m.samplers[i],GL_TEXTURE_MIN_FILTER,s.minFilter);glSamplerParameteri(m.samplers[i],GL_TEXTURE_MAG_FILTER,s.magFilter);}m.definition.maps[i].embedded=TextureData{};}
 // Encoded source images belong to the immutable CPU resource/cooked archive.
 // Retaining them here would copy megabytes in ApplyMaterialOverride on every
 // draw. The GPU material only needs uploaded handles and lightweight settings.
 for(auto& map:m.definition.maps)std::vector<uint8_t>().swap(map.encodedImage);
 MaterialHandle handle;if(m_freeMaterials.empty()){handle.id=unsigned(m_materials.size());m_materials.push_back(std::move(m));}else{handle.id=m_freeMaterials.back();m_freeMaterials.pop_back();m.generation=m_materials[handle.id].generation;handle.generation=m.generation;m_materials[handle.id]=std::move(m);}
 if(m_render->trackShadowResources)++m_shadowResourceRevision;
 return handle;
}
bool Renderer::UploadMeshMap(MeshHandle mesh,const MeshData& data,size_t material,size_t map){
 JUDAS_PROFILE_SCOPE("Mesh texture upload unit");
 auto* gpu=GetMesh(mesh);if(!gpu||material>=gpu->materials.size()||map>=6)return false;
 auto handle=gpu->materials[material];if(!ValidMaterial(handle))return false;
 const auto& definition=data.materials.at(material);const auto& image=definition.maps[map];
 auto& m=m_materials[handle.id];if(!image.embedded.HasImage())return true;
 auto acquired=AcquireMaterialImage(image.embedded,(map==0||map==4)&&definition.model!=MaterialModel::Legacy);
 if(!acquired.first.IsValid())return false;
 ReleaseMaterialImage(m.textures[map],m.imageKeys[map]);
 if(m.samplers[map])glDeleteSamplers(1,&m.samplers[map]);
 m.textures[map]=acquired.first;m.imageKeys[map]=std::move(acquired.second);
 glGenSamplers(1,&m.samplers[map]);auto& s=image.sampler;
 glSamplerParameteri(m.samplers[map],GL_TEXTURE_WRAP_S,s.wrapS);glSamplerParameteri(m.samplers[map],GL_TEXTURE_WRAP_T,s.wrapT);
 glSamplerParameteri(m.samplers[map],GL_TEXTURE_MIN_FILTER,s.minFilter);glSamplerParameteri(m.samplers[map],GL_TEXTURE_MAG_FILTER,s.magFilter);return true;
}
void Renderer::DestroyMaterial(MaterialHandle handle){if(!ValidMaterial(handle))return;auto& m=m_materials[handle.id];
 if(m.samplers[5])for(auto& mesh:m_meshes){
  mesh.relief.erase(std::remove_if(mesh.relief.begin(),mesh.relief.end(),[&](const auto& patch){
   if(patch.sampler!=m.samplers[5])return false;
   ReleaseRelief(patch);return true;
  }),mesh.relief.end());
 }
 for(size_t i=0;i<m.textures.size();++i)ReleaseMaterialImage(m.textures[i],m.imageKeys[i]);
 for(auto s:m.samplers)if(s)glDeleteSamplers(1,&s);
 auto generation=m.generation;m={};m.generation=generation;if(generation!=0xFFFFFFFFu){++m.generation;m_freeMaterials.push_back(handle.id);}if(m_render->trackShadowResources)++m_shadowResourceRevision;}

GLuint Renderer::MaterialMapSampler(const GpuMaterial* material, unsigned map,
                                    TextureHandle texture, bool eligible) {
 if(!material)return 0;
 const auto authored=material->samplers[map];
 if(!eligible||!authored||m_graphicsQuality.materialAnisotropy==1||
    !ValidTexture(texture)||m_textures[texture.id].mipCount<=1)return authored;
 const auto& settings=material->definition.maps[map].sampler;
 if(settings.minFilter!=GL_LINEAR_MIPMAP_LINEAR||settings.magFilter!=GL_LINEAR)return authored;
 const auto result=m_anisotropicSamplers.try_emplace({settings.wrapS,settings.wrapT},0);
 auto& sampler=result.first->second;
 if(result.second){
  glGenSamplers(1,&sampler);
  if(sampler){
   glSamplerParameteri(sampler,GL_TEXTURE_WRAP_S,settings.wrapS);
   glSamplerParameteri(sampler,GL_TEXTURE_WRAP_T,settings.wrapT);
   glSamplerParameteri(sampler,GL_TEXTURE_MIN_FILTER,GL_LINEAR_MIPMAP_LINEAR);
   glSamplerParameteri(sampler,GL_TEXTURE_MAG_FILTER,GL_LINEAR);
   glSamplerParameterf(sampler,kMaterialAnisotropyParameter,float(m_graphicsQuality.materialAnisotropy));
  }
 }
 return sampler?sampler:authored;
}
EnvironmentHandle Renderer::CreateEnvironment(const EnvironmentData& data){
 if(data.specular.empty()||data.diffuse.pixels.empty()||data.brdf.empty())return {};
 GpuEnvironment e;e.alive=true;e.levels=unsigned(data.specular.size());GLint previous;glGetIntegerv(GL_TEXTURE_BINDING_2D,&previous);
 auto setup=[](GLuint texture,bool mip){glBindTexture(GL_TEXTURE_2D,texture);glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_MIN_FILTER,mip?GL_LINEAR_MIPMAP_LINEAR:GL_LINEAR);glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_MAG_FILTER,GL_LINEAR);glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_WRAP_S,GL_REPEAT);glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_WRAP_T,GL_CLAMP_TO_EDGE);};
 glGenTextures(1,&e.specular);setup(e.specular,true);for(size_t i=0;i<data.specular.size();++i){auto& l=data.specular[i];glTexImage2D(GL_TEXTURE_2D,GLint(i),GL_RGB16F,l.width,l.height,0,GL_RGB,GL_FLOAT,l.pixels.data());e.bytes+=size_t(l.width)*l.height*6;}glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_MAX_LEVEL,GLint(data.specular.size()-1));
 glGenTextures(1,&e.diffuse);setup(e.diffuse,false);auto& d=data.diffuse;glTexImage2D(GL_TEXTURE_2D,0,GL_RGB16F,d.width,d.height,0,GL_RGB,GL_FLOAT,d.pixels.data());e.bytes+=size_t(d.width)*d.height*6;
 glGenTextures(1,&e.brdf);setup(e.brdf,false);glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_WRAP_S,GL_CLAMP_TO_EDGE);glTexImage2D(GL_TEXTURE_2D,0,GL_RG16F,data.brdfSize,data.brdfSize,0,GL_RG,GL_FLOAT,data.brdf.data());e.bytes+=size_t(data.brdfSize)*data.brdfSize*4;
 glBindTexture(GL_TEXTURE_2D,GLuint(previous));EnvironmentHandle handle{unsigned(m_environments.size())};m_environments.push_back(e);return handle;
}
void Renderer::DestroyEnvironment(EnvironmentHandle handle){if(!handle.IsValid()||handle.id>=m_environments.size())return;auto& e=m_environments[handle.id];if(!e.alive)return;glDeleteTextures(1,&e.specular);glDeleteTextures(1,&e.diffuse);glDeleteTextures(1,&e.brdf);e={};}
void Renderer::SetSceneAppearance(bool linear,float exposure,EnvironmentHandle environment,float intensity,const glm::quat& rotation,bool background,const glm::vec3& colour){glClearColor(colour.x,colour.y,colour.z,1);m_weatherBackground=colour;m_linearRendering=linear;m_exposure=exposure;m_environment=environment;m_environmentIntensity=intensity;m_environmentRotation=glm::normalize(rotation);m_environmentBackground=background;m_rooms={};m_diffuseProbe.reset();}
void Renderer::BindMaterial(const GpuMaterial* gpu, const MaterialBinding& binding,
                            TextureHandle generated, const glm::vec3&, float alpha, bool shadow, bool solid) {
 ++m_stats.materialApplications;
 const auto program=shadow?m_shadowShaderProgram:ColourProgram(solid);
 const auto publish=[&](const JudasRender::MaterialUniformBatch& uniforms,
                        MaterialModel model,bool doubleSided){
  // Other writers (notably terrain) invalidate the material-owned uniforms.
  const auto location=[&](const char* name){return shadow?glGetUniformLocation(program,name):MaterialUniform(name,solid);};
  if(m_materialUniformState[shadow?1:0].Publish(uniforms,program,location,true))++m_stats.materialUniformPublishes;
  else ++m_stats.materialUniformReuses;
  if(model==MaterialModel::Legacy||doubleSided)glDisable(GL_CULL_FACE);
  else {glEnable(GL_CULL_FACE);glCullFace(GL_BACK);}
  glActiveTexture(GL_TEXTURE0);
 };
 if(shadow&&binding.overrides.alpha.value_or(gpu?gpu->definition.alpha:MaterialAlpha::Opaque)==MaterialAlpha::Opaque){
  // Opaque depth samples never read the base texture or cutout uniforms.
  // Publish the mode so a preceding masked draw cannot discard this caster.
  static const auto opaque=[]{
   JudasRender::MaterialUniformBatch uniforms;
   uniforms.Int("uAlphaMode",int(MaterialAlpha::Opaque));
   return uniforms;
  }();
  publish(opaque,gpu?gpu->definition.model:MaterialModel::Legacy,
          binding.overrides.doubleSided.value_or(gpu&&gpu->definition.doubleSided));
  return;
 }
 static const auto legacy=[] {
  MaterialDefinition material;
  material.model=MaterialModel::Legacy;
  return material;
 }();
 const auto& authored=gpu?gpu->definition:legacy;
 auto mapTexture=[&](unsigned index){return binding.textureOverrides[index]?binding.textures[index]:(gpu?gpu->textures[index]:TextureHandle{});};
 auto base=binding.textureOverrides[0]?binding.textures[0]:(generated.IsValid()?generated:mapTexture(0));
 const auto bindBase=[&](bool anisotropic) {
  if(m_activeTarget.IsValid()&&base.IsValid()&&base.id==RenderTargetTexture(m_activeTarget).id){base={};++m_stats.feedbackFallbacks;}
  glActiveTexture(GL_TEXTURE0);
  glBindTexture(GL_TEXTURE_2D,ResolveTexture(base));
  glBindSampler(0,gpu&&(binding.textureOverrides[0]||!generated.IsValid())?
       MaterialMapSampler(gpu,0,base,anisotropic&&!binding.textureOverrides[0]):0);
 };
 if(shadow){
  const auto& o=binding.overrides;
  const auto& map=authored.maps[0];
  const glm::vec4 mapTransform(map.scale,map.offset);
  const glm::vec4 uv(o.uvScale.value_or(authored.uvScale),o.uvOffset.value_or(authored.uvOffset));
  JudasRender::MaterialUniformBatch uniforms;
  uniforms.Int("uAlphaMode",int(o.alpha.value_or(authored.alpha)));
  uniforms.Float("uAlphaCutoff",o.alphaCutoff.value_or(authored.alphaCutoff));
  uniforms.Int("uFlipV",authored.flipV);
  uniforms.Vec4("uUVTransform",glm::value_ptr(uv));
  uniforms.Int("uMapUVSet[0]",map.uvSet);
  uniforms.Vec4("uMapUVTransform[0]",glm::value_ptr(mapTransform));
  uniforms.Float("uMapUVRotation[0]",map.rotation);
  uniforms.Int("uTexture",0);
  uniforms.Float("uAlphaFactor",o.baseColor.value_or(authored.baseColor).a*alpha);
  bindBase(false);
  publish(uniforms,authored.model,o.doubleSided.value_or(authored.doubleSided));
  return;
 }
 // Texture handles are already resolved by mapTexture. Read scalar overrides
 // directly so a draw never copies image data or asset strings.
 const auto& m=authored;
 const auto& o=binding.overrides;
 const auto mode=o.alpha.value_or(m.alpha);
 JudasRender::MaterialUniformBatch uniforms;
 uniforms.Int("uAlphaMode",int(mode));
 uniforms.Float("uAlphaCutoff",o.alphaCutoff.value_or(m.alphaCutoff));
 uniforms.Int("uFlipV",m.flipV);
 const glm::vec4 uv(o.uvScale.value_or(m.uvScale),o.uvOffset.value_or(m.uvOffset));
 uniforms.Vec4("uUVTransform",glm::value_ptr(uv));
 const char* uvSets[]={"uMapUVSet[0]","uMapUVSet[1]","uMapUVSet[2]","uMapUVSet[3]","uMapUVSet[4]"};
 const char* uvTransforms[]={"uMapUVTransform[0]","uMapUVTransform[1]","uMapUVTransform[2]","uMapUVTransform[3]","uMapUVTransform[4]"};
 const char* uvRotations[]={"uMapUVRotation[0]","uMapUVRotation[1]","uMapUVRotation[2]","uMapUVRotation[3]","uMapUVRotation[4]"};
 for(unsigned i=0;i<5;++i){
  const auto& map=m.maps[i]; const glm::vec4 transform(map.scale,map.offset);
  uniforms.Int(uvSets[i],map.uvSet);
  uniforms.Vec4(uvTransforms[i],glm::value_ptr(transform));
  uniforms.Float(uvRotations[i],map.rotation);
 }
 if(m.model!=MaterialModel::Legacy)base=ColourTexture(base);
 // Resolve colour views before binding unit zero: an owner-thread upload can
 // temporarily change texture state. Texture/sampler binding is never cached.
 auto emissionTexture=mapTexture(4);
 if(m.model!=MaterialModel::Legacy)emissionTexture=ColourTexture(emissionTexture);
 const bool anisotropic=mode==MaterialAlpha::Opaque;
 bindBase(anisotropic);
  if(m_capabilities.modernTier){
   // Ordinary mesh and terrain draws are mutually exclusive on unit 12.
   const bool pom=gpu && m.relief==MaterialDefinition::Relief::Parallax &&
       m.heightScale>0 && ValidTexture(gpu->textures[5]);
   uniforms.Float("uParallax",pom?m.heightScale:0.f);
   if(pom){
    uniforms.Int("uTerrainDetailNormal",12);
    glActiveTexture(GL_TEXTURE12);
    glBindTexture(GL_TEXTURE_2D,ResolveTexture(gpu->textures[5]));
    glBindSampler(12,gpu->samplers[5]);
   }
  }
  uniforms.Int("uMaterialModel",int(m.model));
  uniforms.Int("uHairShading",binding.hairShading);
  uniforms.Int("uModern",m_linearRendering);
  uniforms.Int("uBaseLinear",ValidTexture(base)&&(m_textures[base.id].sceneLinear||m_textures[base.id].srgb));
  uniforms.Vec4("uBaseFactor",glm::value_ptr(o.baseColor.value_or(m.baseColor)));
  uniforms.Float("uMetallic",o.metallic.value_or(m.metallic)); uniforms.Float("uRoughness",o.roughness.value_or(m.roughness));
  uniforms.Float("uNormalStrength",o.normalStrength.value_or(m.normalStrength)); uniforms.Float("uOcclusionStrength",o.occlusionStrength.value_or(m.occlusionStrength));
  uniforms.Vec3("uEmission",glm::value_ptr(o.emissive.value_or(m.emissive))); uniforms.Float("uEmissionIntensity",o.emissiveIntensity.value_or(m.emissiveIntensity));
  uniforms.Int("uEmissiveLinear",ValidTexture(emissionTexture)&&(m_textures[emissionTexture.id].srgb||m_textures[emissionTexture.id].sceneLinear));
  const char* names[]={"uMR","uNormal","uOcclusion","uEmissive"};
  const char* present[]={"uHasMR","uHasNormal","uHasOcclusion","uHasEmissive"};
  for(unsigned i=1;i<5;++i){
   const auto texture=i==4?emissionTexture:mapTexture(i);
   glActiveTexture(GL_TEXTURE0+4+i); glBindTexture(GL_TEXTURE_2D,ResolveTexture(texture));
   glBindSampler(4+i,MaterialMapSampler(gpu,i,texture,anisotropic&&!binding.textureOverrides[i]));
   uniforms.Int(names[i-1],int(4+i)); uniforms.Int(present[i-1],texture.IsValid());
  }
  const GpuEnvironment* env=m_environment.IsValid()&&m_environment.id<m_environments.size()&&m_environments[m_environment.id].alive?&m_environments[m_environment.id]:nullptr;
  const GpuEnvironment* brdfSource=env;
#if !defined(__ANDROID__) && !defined(__EMSCRIPTEN__)
  const bool bounce=m_linearRendering && m_diffuseProbe.has_value();
  uniforms.Int("uBounceEnabled",bounce);
  if(bounce){
   const auto& d=*m_diffuseProbe;
   uniforms.Vec4("uBounceCentre",glm::value_ptr(glm::vec4(d.centre,d.fade)));
   uniforms.Vec3("uBounceHalfSize",glm::value_ptr(d.halfSize));
   uniforms.Mat3("uBouncePositive",glm::value_ptr(glm::mat3(d.faces[0],d.faces[1],d.faces[2])));
   uniforms.Mat3("uBounceNegative",glm::value_ptr(glm::mat3(d.faces[3],d.faces[4],d.faces[5])));
  }
  auto bindRoom = [&](unsigned slot, const char* levels, const char* sampler,
                      const char* centre, const char* halfSize) {
   const auto& probe=m_rooms[slot];
   const auto map=probe.map;
   if(!map.IsValid() || map.id>=m_environments.size() || !m_environments[map.id].alive){
    uniforms.Float(levels,0.f);
    return;
   }
   const auto& room=m_environments[map.id];
   if(!brdfSource) brdfSource=&room;
   const unsigned unit=18+slot;
   glActiveTexture(GL_TEXTURE0+unit);
   glBindTexture(GL_TEXTURE_2D,room.specular);
   glBindSampler(unit,0);
   uniforms.Int(sampler,int(unit));
   uniforms.Float(levels,float(room.levels));
   uniforms.Vec4(centre,glm::value_ptr(glm::vec4(probe.centre,probe.blend)));
   uniforms.Vec4(halfSize,glm::value_ptr(glm::vec4(probe.halfSize,probe.intensity)));
  };
  if(m_capabilities.limits.fragmentTextureUnits>=19)
   bindRoom(0,"uRoomLevels","uRoomMap","uRoomCentre","uRoomHalfSize");
  if(m_capabilities.limits.fragmentTextureUnits>=20)
   bindRoom(1,"uRoomLevelsB","uRoomMapB","uRoomCentreB","uRoomHalfSizeB");
#endif
  uniforms.Int("uEnvironmentEnabled",env!=nullptr);
  uniforms.Float("uEnvironmentIntensity",m_environmentIntensity);
  uniforms.Float("uEnvLevels",env?float(env->levels):1);
  const auto inverse=glm::mat3_cast(glm::conjugate(m_environmentRotation));
  uniforms.Mat3("uEnvironmentInverse",glm::value_ptr(inverse));
  const char* envNames[]={"uEnvDiffuse","uEnvSpecular","uBRDF"};
  const GLuint textures[]={env?env->diffuse:0,env?env->specular:0,brdfSource?brdfSource->brdf:0};
  for(unsigned i=0;i<3;++i){
   glActiveTexture(GL_TEXTURE0+9+i); glBindTexture(GL_TEXTURE_2D,textures[i]); glBindSampler(9+i,0);
   uniforms.Int(envNames[i],int(9+i));
  }
 publish(uniforms,m.model,o.doubleSided.value_or(m.doubleSided));
}
void Renderer::FlushMaterialBlends(){
 if(m_blendDraws.empty())return;
 JUDAS_PROFILE_SCOPE("Material transparency");RendererProfileScope gpu(*this,"Material transparency");
 std::stable_sort(m_blendDraws.begin(),m_blendDraws.end(),[](const auto& a,const auto& b){return a.depth>b.depth;});auto bindings=m_materialBindings;auto layer=m_renderLayer;
 m_flushingBlends=true;BeginTransparentPass();for(auto& d:m_blendDraws){m_renderLayer=d.layer;m_materialBindings=d.materials;DrawMesh(d.mesh,d.position,d.rotation,d.scale,d.texture,d.tint,d.alpha,d.skin.empty()?nullptr:&d.skin,&d.hiddenParts);}EndTransparentPass();m_flushingBlends=false;m_materialBindings=std::move(bindings);m_renderLayer=layer;m_blendDraws.clear();
}
void Renderer::BeginLinearPass(int width,int height){
 if(m_linearPass)return;
 glGetIntegerv(GL_DRAW_FRAMEBUFFER_BINDING,&m_outputFramebuffer);
 // Cache by camera output size: main and M33 targets do not reallocate each frame.
 const auto suspended = [&](const auto& target) {
     return m_suspendedLinearPass.active && target.fbo == m_suspendedLinearPass.target.fbo;
 };
 auto existing = std::find_if(m_linearTargets.begin(), m_linearTargets.end(), [&](const auto& target) {
     return target.width == width && target.height == height && !suspended(target);
 });
 if(existing==m_linearTargets.end()){
  LinearTarget target;target.width=width;target.height=height;glGenFramebuffers(1,&target.fbo);glBindFramebuffer(GL_FRAMEBUFFER,target.fbo);
  auto texture=[&](GLuint& t,GLint format,GLenum channels,GLenum type){glGenTextures(1,&t);glBindTexture(GL_TEXTURE_2D,t);glTexImage2D(GL_TEXTURE_2D,0,format,width,height,0,channels,type,nullptr);glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_MIN_FILTER,GL_NEAREST);glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_MAG_FILTER,GL_NEAREST);glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_WRAP_S,GL_CLAMP_TO_EDGE);glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_WRAP_T,GL_CLAMP_TO_EDGE);};
  texture(target.color,GL_RGBA16F,GL_RGBA,GL_FLOAT);texture(target.depth,GL_DEPTH_COMPONENT24,GL_DEPTH_COMPONENT,GL_UNSIGNED_INT);glFramebufferTexture2D(GL_FRAMEBUFFER,GL_COLOR_ATTACHMENT0,GL_TEXTURE_2D,target.color,0);glFramebufferTexture2D(GL_FRAMEBUFFER,GL_DEPTH_ATTACHMENT,GL_TEXTURE_2D,target.depth,0);
  if(glCheckFramebufferStatus(GL_FRAMEBUFFER)!=GL_FRAMEBUFFER_COMPLETE){std::fprintf(stderr,"HDR framebuffer incomplete\n");glDeleteFramebuffers(1,&target.fbo);glDeleteTextures(1,&target.color);glDeleteTextures(1,&target.depth);glBindFramebuffer(GL_FRAMEBUFFER,GLuint(m_outputFramebuffer));m_linearRendering=false;return;}
  // Keep the bounded resize cache, but a suspended main chart still contains
  // live pixels. Evict an inactive chart even when size churn reaches it first.
  if (m_linearTargets.size() == 8) {
      const auto victim = std::find_if(m_linearTargets.begin(), m_linearTargets.end(),
                                       [&](const auto& chart) { return !suspended(chart); });
      // Only one chart can be suspended: recursive target scopes are rejected.
      auto old = *victim;
      glDeleteFramebuffers(1, &old.fbo);
      glDeleteTextures(1, &old.color);
      glDeleteTextures(1, &old.depth);
      m_linearTargets.erase(victim);
  }
  m_linearTargets.push_back(target);existing=m_linearTargets.end()-1;
 }
 m_hdrFbo=existing->fbo;m_hdrColor=existing->color;m_hdrDepth=existing->depth;m_hdrWidth=width;m_hdrHeight=height;
 glBindFramebuffer(GL_FRAMEBUFFER,m_hdrFbo);
#if !defined(__ANDROID__) && !defined(__EMSCRIPTEN__)
 glDisable(GL_FRAMEBUFFER_SRGB);
#endif
glClear(GL_COLOR_BUFFER_BIT|GL_DEPTH_BUFFER_BIT);m_linearPass=true;
}
void Renderer::ResolveLinearPass(bool sceneLinear){
 if(!m_linearPass)return;
 JUDAS_PROFILE_SCOPE("Display resolve");RendererProfileScope gpu(*this,"Display resolve",m_activeTarget.IsValid()?m_activeTarget.id:0);
 if(!m_outputProgram){const char* vs=R"(#version 330 core
out vec2 uv;void main(){vec2 p=vec2((gl_VertexID<<1)&2,gl_VertexID&2);uv=p;gl_Position=vec4(p*2.0-1.0,0,1);})";
 const auto fs=std::string(R"(#version 330 core
in vec2 uv;out vec4 result;uniform sampler2D image,depthImage,environment;uniform bool background,linearOutput;uniform float exposure,intensity;uniform mat4 inverseViewProjection;uniform mat3 environmentInverse;uniform vec3 eye;
)") + JudasRender::Shaders::DisplayTransformSource() + R"(
void main(){
)"
#ifdef __EMSCRIPTEN__
 "gl_FragDepth=texelFetch(depthImage,ivec2(gl_FragCoord.xy),0).r;\n"
#endif
 R"(vec3 colour=texture(image,uv).rgb;if(background&&texture(depthImage,uv).r>=0.999999){vec4 w=inverseViewProjection*vec4(uv*2.0-1.0,1,1);vec3 d=environmentInverse*normalize(w.xyz/w.w-eye);vec2 e=vec2(atan(d.z,d.x)/6.28318530718,acos(clamp(d.y,-1.0,1.0))/3.14159265359);colour=textureLod(environment,e,0.0).rgb*intensity;}if(linearOutput){result=vec4(max(colour,vec3(0.0)),1);return;}result=vec4(JudasDisplayColour(colour,exposure),1.0);})";
 GLuint v=0,f=0;if(!CompileShader(GL_VERTEX_SHADER,vs,v)||!CompileShader(GL_FRAGMENT_SHADER,fs.c_str(),f)||!LinkProgram(v,f,m_outputProgram)){glDeleteShader(v);glDeleteShader(f);m_linearPass=false;return;}glDeleteShader(v);glDeleteShader(f);glGenVertexArrays(1,&m_outputVao);
 }
 glBindFramebuffer(GL_FRAMEBUFFER,GLuint(m_outputFramebuffer));glViewport(0,0,m_hdrWidth,m_hdrHeight);glDisable(GL_DEPTH_TEST);glDisable(GL_BLEND);glDisable(GL_CULL_FACE);
#if !defined(__ANDROID__) && !defined(__EMSCRIPTEN__)
 glDisable(GL_FRAMEBUFFER_SRGB);
#endif
#ifdef __EMSCRIPTEN__
 // WebGL forbids depth blits between unlike formats. The browser chooses
 // the canvas format, so resolve depth alongside colour in the same draw.
 GLint depthFunc;
 GLboolean depthMask;
 glGetIntegerv(GL_DEPTH_FUNC,&depthFunc);
 glGetBooleanv(GL_DEPTH_WRITEMASK,&depthMask);
 glEnable(GL_DEPTH_TEST);
 glDepthFunc(GL_ALWAYS);
 glDepthMask(GL_TRUE);
#endif
glUseProgram(m_outputProgram);
 auto loc=[&](const char* n){return glGetUniformLocation(m_outputProgram,n);};
 glActiveTexture(GL_TEXTURE0);glBindSampler(0,0);glBindTexture(GL_TEXTURE_2D,m_hdrColor);glUniform1i(loc("image"),0);glActiveTexture(GL_TEXTURE1);glBindTexture(GL_TEXTURE_2D,m_hdrDepth);glBindSampler(1,0);glUniform1i(loc("depthImage"),1);
 const GpuEnvironment* e=m_environment.IsValid()&&m_environment.id<m_environments.size()&&m_environments[m_environment.id].alive?&m_environments[m_environment.id]:nullptr;glActiveTexture(GL_TEXTURE2);glBindSampler(2,0);glBindTexture(GL_TEXTURE_2D,e?e->specular:0);glUniform1i(loc("environment"),2);glUniform1i(loc("background"),m_environmentBackground&&e);glUniform1i(loc("linearOutput"),sceneLinear);glUniform1f(loc("exposure"),m_exposure);glUniform1f(loc("intensity"),m_environmentIntensity);auto inv=glm::inverse(m_projection*m_view);auto rotation=glm::mat3_cast(glm::conjugate(m_environmentRotation));auto eye=glm::vec3(glm::inverse(m_view)[3]);glUniformMatrix4fv(loc("inverseViewProjection"),1,GL_FALSE,glm::value_ptr(inv));glUniformMatrix3fv(loc("environmentInverse"),1,GL_FALSE,glm::value_ptr(rotation));glUniform3fv(loc("eye"),1,glm::value_ptr(eye));glBindVertexArray(m_outputVao);glDrawArrays(GL_TRIANGLES,0,3);glBindVertexArray(0);
#ifdef __EMSCRIPTEN__
 glDepthFunc(GLenum(depthFunc));
 glDepthMask(depthMask);
#else
 // Preserve scene depth for the editor gizmo/debug pass after display resolve.
 glBindFramebuffer(GL_READ_FRAMEBUFFER,m_hdrFbo);glBindFramebuffer(GL_DRAW_FRAMEBUFFER,GLuint(m_outputFramebuffer));glBlitFramebuffer(0,0,m_hdrWidth,m_hdrHeight,0,0,m_hdrWidth,m_hdrHeight,GL_DEPTH_BUFFER_BIT,GL_NEAREST);glBindFramebuffer(GL_FRAMEBUFFER,GLuint(m_outputFramebuffer));
#endif
 glActiveTexture(GL_TEXTURE0);glEnable(GL_DEPTH_TEST);m_linearPass=false;
}
std::size_t Renderer::AppearanceBytes()const{size_t bytes=0;for(auto& t:m_linearTargets)bytes+=size_t(t.width)*t.height*11;for(auto& e:m_environments)if(e.alive)bytes+=e.bytes;for(const auto& texture:m_textures)if(texture.alive&&texture.colourView.IsValid()&&m_textures[texture.colourView.id].alive)bytes+=m_textures[texture.colourView.id].uploadedBytes;return bytes;}
void Renderer::ShutdownAppearance(){InvalidateMaterialUniformState();m_blendDraws.clear();for(unsigned i=0;i<m_materials.size();++i)DestroyMaterial({i,m_materials[i].generation});for(unsigned i=0;i<m_environments.size();++i)DestroyEnvironment({i});m_materials.clear();m_freeMaterials.clear();m_environments.clear();for(auto& t:m_linearTargets){glDeleteFramebuffers(1,&t.fbo);glDeleteTextures(1,&t.color);glDeleteTextures(1,&t.depth);}m_linearTargets.clear();if(m_outputProgram)glDeleteProgram(m_outputProgram);if(m_outputVao)glDeleteVertexArrays(1,&m_outputVao);m_hdrFbo=m_hdrColor=m_hdrDepth=m_outputProgram=m_outputVao=0;m_hdrWidth=m_hdrHeight=0;m_linearPass=false;for(auto& cache:m_materialUniforms)cache.clear();}
