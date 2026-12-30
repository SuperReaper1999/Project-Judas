/** Current Alpha JudasJS public module. See JUDASJS.md and engine-version.json.
 * M98/M99 operator acceptance recorded 2026-10-17; later checks do not imply human acceptance.
 * M99 physical-phone testing used Android-to-Linux USB forwarding; Wi-Fi remains unvalidated.
 * Platform and hardware qualification are recorded separately in ALPHA_SUPPORT_MATRIX.md / WINDOWS.md.
 * Tooling only, no TS runtime. Ordinary returned objects are detached snapshots.
 */
/** Queue a direct async function. Its promise must settle within this checkpoint. */
declare function queueAsyncTask(task: () => Promise<unknown>): void;
declare namespace queueAsyncTask {
  /** Run after the current batch drains and all dispatched tasks fulfill. */
  function after(setup: () => undefined): void;
}

declare module "judas" {
  /** Optional native utility decisions; project scripts own sensing and action execution. */
  export interface UtilityConsideration {
    fact: string; weight?: number; min?: number; max?: number;
    curve?: 'linear' | 'inverse' | 'power'; exponent?: number;
  }
  export interface UtilityAction {
    id: string; weight?: number; mode?: 'product' | 'mean';
    cooldown?: number; minCommitment?: number; interruptible?: boolean;
    requiredFacts?: string[]; considerations?: UtilityConsideration[];
  }
  export interface UtilityDefinition {
    version?: 1; name?: string; interval?: number; initialDelay?: number;
    switchAdvantage?: number; actions: UtilityAction[];
  }
  /** Stable project target key, not necessarily an entity or world position. */
  export interface UtilitySelection {action: string; target: string;}
  export interface UtilityCandidate extends UtilitySelection {
    facts: Record<string, number>; eligible?: boolean; reason?: string;
  }
  export interface UtilityCandidateInspection extends UtilitySelection {
    score: number; eligible: boolean; reason: string;
    considerations: Array<{fact: string; input?: number; normalized?: number; response?: number; weight?: number; contribution?: number; reason?: string}>;
  }
  export interface UtilityDecision {
    selected: UtilitySelection | null; previous: UtilitySelection | null;
    changed: boolean; evaluated: boolean; reason: string;
    elapsed: number; untilEvaluation: number; commitmentRemaining: number;
    name: string; status: string; cooldowns: Record<string, number>;
    candidates?: UtilityCandidateInspection[];
  }
  export interface UtilitySnapshot {
    version: 1; definition: UtilityDefinition; elapsed: number;
    untilEvaluation: number; activeAge: number; selected: UtilitySelection | null;
    status: string; cooldowns: Record<string, number>;
  }
  export interface UtilityActionHandler<Context> {
    start?(context: Context, selection: UtilitySelection): void;
    update?(dt: number, context: Context, selection: UtilitySelection): void;
    stop?(context: Context, selection: UtilitySelection, reason: string): void;
  }
  /** Store snapshot() explicitly in script state. No JS closures are serialized. */
  export class UtilityAgent<Context = Record<string, unknown>> {
    constructor(definition: UtilityDefinition, handlers?: Record<string, UtilityActionHandler<Context>>, name?: string, slotLimit?: 16 | 32);
    tick(dt: number, candidates: UtilityCandidate[] | ((context: Context) => UtilityCandidate[]), context?: Context): UtilityDecision;
    finish(status?: 'success' | 'failure' | 'cancelled', context?: Context): void;
    snapshot(): UtilitySnapshot;
    restore(snapshot: UtilitySnapshot): void;
    readonly inspection: UtilityDecision;
    dispose(): void;
  }

  /** Optional timed observations of published physical entities. */
  export interface AISensingSettings {
    interval?: number; maxResults?: number; maxRaycasts?: number; maxCandidates?: number;
  }
  export interface AISensingOptions {
    visibility?: boolean; planar?: boolean; includeSensors?: boolean;
    includeLayers?: Array<string | number>; excludeLayers?: Array<string | number>;
    requiredTags?: Array<string | number>; excludedTags?: Array<string | number>;
    occluderLayers?: Array<string | number>;
  }
  export interface AISensedTarget {
    entityId: string; position: {x:number;y:number;z:number}; distance: number;
    /** null means visibility was not established, not clear. */
    visible: boolean | null;
  }
  export interface AISensingObservation {
    targets: AISensedTarget[]; cached: boolean; stale: boolean;
    age: number; sampledAt: number; truncated: boolean;
    candidatesConsidered: number; raycasts: number; queryCandidates: number;
  }
  export class AISenses {
    constructor(settings?: AISensingSettings);
    sample(origin: {x:number;y:number;z:number}, radius: number, options?: AISensingOptions): AISensingObservation;
    dispose(): void;
  }
  /** Exclusive, transient world-session claims, independently scoped per object. */
  export class AITargetReservations {
    constructor();
    acquire(target: string, leaseSeconds?: number): boolean;
    available(target: string): boolean;
    release(target: string): boolean;
    releaseAll(): void;
    dispose(): void;
  }

  /** Embedded executable provenance; not game-save/content compatibility. */
  export interface EngineBuildInfo {
    readonly schema: 1;
    readonly version: string;
    readonly release_name: string;
    readonly maturity: string;
    readonly channel: string;
    readonly build_id: string;
    readonly source_revision: string;
    readonly source_tree: string;
    readonly source_dirty: boolean;
    readonly source_fingerprint: string;
    readonly source_origin: string;
    readonly source_untracked_count: number;
    readonly source_untracked_fingerprint: string;
    readonly platform: string;
    readonly architecture: string;
    readonly configuration: string;
    readonly compiler: string;
    readonly compiler_version: string;
  }
  export const engine: {readonly buildInfo: Readonly<EngineBuildInfo>};

  export type SignalPhase = 'fixed' | 'ui';
  /** Disposable world/slot-generation token. Never save for reuse after restore. */
  export type SignalSubscription = string;
  export interface SignalAcceptance {recipients:number;sequence:string|null}
  export interface SignalEvent {name:string;payload:JSONValue;phase:SignalPhase;sequence:string;senderId:EntityId;senderSlot:string;sender:Entity|null}
  export interface SignalStats {subscriptions:number;queuedEvents:number;queuedBytes:number;queuedRecipients:number;accepted:number;delivered:number;skipped:number;rejected:number}
  export const signals: {
    subscribe(name:string,phase?:SignalPhase):SignalSubscription;
    unsubscribe(token:SignalSubscription):boolean;
    emit(name:string,payload?:JSONValue,phase?:SignalPhase):SignalAcceptance;
    send(target:Entity,name:string,payload?:JSONValue,phase?:SignalPhase):SignalAcceptance;
    readonly stats:SignalStats;
  };

  export type EntityId = string;
  export type AssetId = string;
  export type JSONValue = null | boolean | number | string | JSONValue[] | { [key: string]: JSONValue };
  export interface Vec3 { x: number; y: number; z: number }
  export interface Quat extends Vec3 { w: number }
  export interface Transform { position: Vec3; rotation: Quat; scale: Vec3 }
  export interface TransformPatch { position?: Vec3; rotation?: Quat; scale?: Vec3 }
  export type BodyMotionType = "static" | "dynamic" | "kinematic";
  /** Complete world authored-pivot pose; COM follows a linear segment. */
  export interface KinematicTarget {position:Vec3;rotation:Quat}
  export interface MotionTypeOptions {preserveVelocity?:boolean}
  /** Durable command snapshot; actual interval velocities are on Entity. */
  export interface KinematicMotion {
    control:"stopped"|"target"|"velocity";
    target:KinematicTarget;
    linearVelocity:Vec3;angularVelocity:Vec3;
    remainingSeconds:number;targetNextStep:boolean;
  }
  export interface CastPose { position: Vec3; rotation?: Quat }
  export interface Ray { origin: Vec3; direction: Vec3 }
  /** One nearest-hit request, using the scalar cast's coordinates and units. */
  export interface RaycastRequest extends Ray { maximum: number }
  export interface SphereCastRequest extends RaycastRequest { radius: number }
  export interface CapsuleCastRequest { pose: CastPose; radius: number; halfHeight: number; direction: Vec3; maximum: number }
  export interface QueryFilter {
    includeLayers?: string[]; excludeLayers?: string[];
    requiredTags?: string[]; excludedTags?: string[];
    ignored?: Entity[]; includeSensors?: boolean;
  }
  export interface Classification { renderLayer: number; collisionLayer: number; collisionMask: string }
  export interface Vec2 {x:number;y:number}
  export interface SpriteSettings {
    size:Vec2; pivot:Vec2; rect:{x:number;y:number;width:number;height:number}; tint:Quat;
    flipX:boolean;flipY:boolean;nearest:boolean;pixelSnap:boolean;alphaPick:boolean;ySort:boolean;
    sortingLayer:number;order:number;
  }
  export interface SpritePlaybackSettings {
    sheet:AssetId;clip:string;frame:string;time:number;speed:number;playing:boolean;loop:boolean;
  }
  export interface SpriteFrameEvent {id:string;name:string;data:string;time:number;reverse:boolean}
  export interface SpriteAnimationInfo extends SpritePlaybackSettings {
    ready:boolean;sampledFrame:string;events:readonly SpriteFrameEvent[];finished:boolean;overflow:boolean;error:string;
  }
  /** Presentation lens; perspective remains the default. Pixel mode requires orthographic. */
  export interface CameraLens {
    projection:'perspective'|'orthographic';height:number;pixelPerfect:boolean;
    referenceWidth:number;referenceHeight:number;pixelsPerUnit:number;
  }
  export interface CameraRange extends Partial<CameraLens> {near:number;far:number}
  export interface ViewportPoint {x:number;y:number;depth:number;distance:number;behind:boolean;inside:boolean}
  export interface UIElementLayout {offset:{x:number;y:number};size:{x:number;y:number};anchorMin:{x:number;y:number};anchorMax:{x:number;y:number};relativeSize:{x:number;y:number};align:{x:number;y:number}}
  export interface PrefabScriptInit {source?:EntityId;slot:string|number;properties?:Record<string,number|boolean|string|{entity:EntityId}|null>;state?:JSONValue}
  export interface PrefabSpawnOptions {velocity?:Vec3;angularVelocity?:Vec3;scripts?:PrefabScriptInit[]}
  /** Portal views: off-axis frustum at the near plane, camera space (metres). */
  export interface CameraFrustum {left:number;right:number;bottom:number;top:number}
  /** Portal views: world clip plane; the side `normal` faces is kept (oblique near plane). */
  export interface CameraClipPlane {normal:Vec3;point:Vec3}
  /** Render-target camera projection: near/far plus optional frustum/clipPlane (omitted keeps, null clears). */
  export interface CameraProjection extends CameraRange {frustum?:CameraFrustum|null;clipPlane?:CameraClipPlane|null}
  export interface CameraInfo { lens:CameraLens; near:number;far:number; enabled: boolean; shadows:boolean; width: number; height: number; targetWidth:number; targetHeight:number; targetError:string|null; fov:number; updateEveryFrames:number; renderLayers:string[]|null; frustum: CameraFrustum|null; clipPlane: CameraClipPlane|null }
  export interface AudioInfo {
    enabled:boolean;playing:boolean;requested:boolean;ready:boolean;streamed:boolean;loop:boolean;starved:boolean;
    state:"loading"|"seeking"|"ready"|"playing"|"paused"|"ended"|"starved"|"failed";
    error:string|null;position:number|null;duration:number|null;bufferBytes:number;underruns:number;
    dopplerRatio:number;occlusionGain:number;cutoff:number;distanceGain:number;
  }
  export interface AudioSettingsPatch {
    loading?:"buffered"|"streamed";streamPageFrames?:number;group?:string;loop?:boolean;spatial?:boolean;
    volume?:number;pitch?:number;doppler?:number;send?:number;occlusion?:boolean;bypass?:boolean;
    occlusionLayers?:string[];occludedGain?:number;occludedCutoff?:number;
    referenceDistance?:number;maximumDistance?:number;rolloff?:number;attenuation?:"none"|"inverse"|"linear";
  }
  export interface AudioGroup {gain:number;mute:boolean;paused:boolean}
  export interface AudioDiagnostics {voices:number;streams:number;bufferedBytes:number;streamBytes:number;streamHighWater:number;pendingRetirements:number;reverbProcessors:number;underruns:number;decodedFrames:number;occlusionQueries:number;maximumDetachMilliseconds:number}
  export const audio:{group(name:string):AudioGroup|null;setGroup(name:string,settings:Partial<AudioGroup>,fadeSeconds?:number):boolean|null;readonly diagnostics:AudioDiagnostics|null};
  export type ParticleBackend = "cpu" | "auto" | "gpu";
  export type ParticleResponse = "bounce" | "slide" | "stick" | "remove";
  export type ParticleImpactDelivery = "off" | "cosmetic" | "reliable";
  export type ParticleControl = "play" | "pause" | "stop" | "clear" | "restart";
  export interface ParticleSettingsPatch {
    enabled?:boolean; loop?:boolean; localSpace?:boolean; useGravity?:boolean;
    rate?:number; lifetime?:number; size?:number; endSize?:number;
    color?:{r:number;g:number;b:number;a:number}; endColor?:{r:number;g:number;b:number;a:number};
    burst?:number; maxParticles?:number; seed?:number; textureAsset?:AssetId|null;
    velocity?:Vec3; velocityVariation?:Vec3; spread?:Vec3; acceleration?:Vec3;
    backend?:ParticleBackend; collision?:boolean; useWind?:boolean;
    collisionRadius?:number; restitution?:number; friction?:number; response?:ParticleResponse;
    /** Registered names, an exact unsigned decimal 64-bit mask, or null for all layers. */
    collisionLayers?:string[]|string|null; maxContacts?:number;
    /** Opt-in emitter-local capture box; its world AABB follows position/rotation/scale.
     * Cover every required particle sweep. Leaving coverage reports a query failure,
     * retaining motion at the last safe point; it never implies empty space. */
    collisionRegion?:boolean; collisionRegionOffset?:Vec3; collisionRegionHalfExtents?:Vec3;
    impacts?:ParticleImpactDelivery; impactCellSize?:number; impactWeight?:number; maxImpactCells?:number;
  }
  export type ParticleSettings = Omit<Required<ParticleSettingsPatch>, "collisionLayers"> & {collisionLayers:string};
  export interface ParticleRuntimeStats {
    requested:ParticleBackend;
    /** Actual backend; null when required GPU is unavailable. Auto is request policy only. */
    active:"cpu"|"gpu"|null;
    live:number; simulated:number; contacts:number; queryFailures:number;
    queuedImpacts:number; deliveredImpacts:number; cosmeticDropped:number;
    snapshotBodies:number; snapshotColliders:number; snapshotTriangles:number;
    gpuBytes:number; geometryUploads:number; stateTransferBytes:number;
    paused:boolean; backpressure:boolean; pendingStep:boolean;
    simulationMs:number; snapshotMs:number; diagnostic:string;
  }
  export interface ParticleImpact {
    /** Exact unsigned 64-bit identities and ordering tokens. */
    sequence:string; tick:string; receiver:EntityId; geometryRevision:string;
    childKey:number; feature:number|null;
    /** Historical absolute position; survives later world-origin changes. */
    position:Vec3;
    /** Historical body-COM-local position; not the authored entity pivot. */
    localPosition:Vec3;
    normal:Vec3; localNormal:Vec3; velocity:Vec3; surfaceVelocity:Vec3;
    color:{r:number;g:number;b:number;a:number}; size:number; age:number;
    count:number; weight:number;
  }
  export interface CastHit {
    physicalMaterial:AssetId|null;
    surface:string|null;
    entity: Entity | null; entityId: EntityId; bodyId: number;
    point: Vec3; normal: Vec3; distance: number; fraction: number;
    primitiveIndex: number; initialOverlap: boolean; shape: "cylinder" | "capsule" | "sphere" | "box" | "terrain" | "hull" | "triangle-mesh" | "planar";
    childKey:number;feature:number|null;
  }
  export interface FluidSample { immersion: number; density: number; velocity: Vec3; acceleration: Vec3 }
  export type ResourceStatus = "unloaded"|"queued"|"loading"|"cpu-ready"|"ready"|"failed"|"cancelled";
  export interface AppearanceSettings {
    backgroundColor:Vec3;linearRendering:boolean;exposure:number;
    sunEnabled:boolean;sunIntensity:number;
    /** Finite nonzero world-space direction toward the light; normalized on write. */
    sunDirection:Vec3;sunColor:Vec3;ambientColor:Vec3;
    environmentAsset:AssetId;environmentIntensity:number;environmentRotation:Quat;environmentBackground:boolean;
  }
  export interface Appearance extends AppearanceSettings {readonly environmentStatus:ResourceStatus;readonly environmentError:string}
  export type MaterialTarget = number|string;
  export interface MaterialTextures {baseColor:AssetId;metallicRoughness:AssetId;normal:AssetId;occlusion:AssetId;emissive:AssetId}
  export interface MaterialParameters {
    uvScale?:{x:number;y:number};uvOffset?:{x:number;y:number};baseColor?:Vec3 & {a:number};
    metallic?:number;roughness?:number;emissive?:Vec3;emissiveIntensity?:number;
    alphaMode?:"opaque"|"mask"|"blend";alphaCutoff?:number;normalStrength?:number;occlusionStrength?:number;doubleSided?:boolean;
    /** Registered image IDs; an empty string explicitly removes that map. */
    textures?:Partial<MaterialTextures>;
  }
  export interface MaterialState {
    wetness:number;wetDarkening:number;wetSmoothing:number;
    uvScale:{x:number;y:number};uvOffset:{x:number;y:number};asset:AssetId;ready:boolean;
    status:"ready"|"pending"|"failed";error:string;model:"legacy"|"pbr"|"unlit";
    alphaMode:"opaque"|"mask"|"blend";alphaCutoff:number;normalStrength:number;occlusionStrength:number;doubleSided:boolean;
    baseColor:Vec3 & {a:number};metallic:number;roughness:number;emissive:Vec3;emissiveIntensity:number;
    textures:MaterialTextures;overridden:boolean;
  }
  export class Material {
    constructor(entityId:EntityId,slot?:MaterialTarget);
    entityId:EntityId;slot:MaterialTarget;
    readonly state:MaterialState;
    assign(asset:AssetId):boolean;
    set(parameters:MaterialParameters):boolean;
    clearOverrides():boolean;
  }
  export interface ColliderShapeInfo {
    type:"box"|"sphere"|"compound"|"hull"|"triangle-mesh"|"terrain"|"cylinder"|"capsule"|"planar";
    key:number;position:Vec3;rotation:Quat;halfExtents:Vec3|null;radius:number|null;halfHeight:number|null;
    asset:AssetId|null;vertexCount:number;triangleCount:number;twoSided:boolean;
  }
  export interface ColliderInfo extends ColliderShapeInfo {
    centerOfMassOffset:Vec3;enabled:boolean;sensor:boolean;children:ColliderShapeInfo[];
  }
  export interface ClosestPointHit {
    entity:Entity|null;entityId:EntityId;bodyId:number;point:Vec3;
    normal:Vec3|null;distance:number;contains:boolean|null;
    primitiveIndex:number;childKey:number;feature:number|null;
  }
  export interface ModelPart { readonly identity: string; readonly materialSlot: number; readonly triangles: number; readonly visible: boolean }
  export interface RootMotion { readonly translation: Vec3; readonly rotation: Quat; readonly extracted: boolean }
  export interface EntityGravityState {
    mode:"spatial"|"uniform"|"field";
    available:boolean;
    /** Live selected source ID, null for other modes or missing source. */
    sourceId:EntityId|null;
    source:Entity|null;
    acceleration:Vec3;
  }
  /** Optional owner-local intent, no automatic child/articulation inheritance. */
  export class EntityGravity {
    constructor(id:EntityId);id:EntityId;
    readonly state:EntityGravityState;
    readonly acceleration:Vec3;
    select(source:Entity):boolean;
    setUniform(acceleration:Vec3):boolean;
    clear():boolean;
  }
  export interface WeatherProfile {
    cloudCoverage:number;cloudDensity:number;cloudBase:number;cloudThickness:number;
    rain:number;snow:number;fog:number;
    /** World-space m/s in JS; authored component wind is owner-local. */
    wind:Vec3;
    gust:number;lightningRate:number;
    tornado:number;tornadoRadius:number;tornadoHeight:number;tornadoSpeed:number;
  }
  export interface WeatherState {
    readonly current:WeatherProfile;readonly target:WeatherProfile;
    readonly time:number;readonly transitionElapsed:number;readonly transitionDuration:number;
    /** Current local simulation metres, not absolute planet coordinates. */
    readonly tornadoPosition:Vec3;
    readonly lightningSequence:string;readonly lightningPosition:Vec3;readonly lightningFlash:number;
  }
  export interface WeatherQuery {
    readonly wind:Vec3;readonly up:Vec3;readonly altitude:number;readonly airDensity:number;
    readonly rain:number;readonly snow:number;readonly fog:number;readonly cloudCoverage:number;
    readonly tornadoPosition:Vec3;readonly lightningFlash:number;
  }
  export class Weather {
    constructor(id:EntityId);id:EntityId;
    readonly valid:boolean;
    /** Authoritative mutation: call in fixedUpdate. */
    enabled:boolean;
    readonly state:WeatherState;
    /** Smooth from the current profile; duration 0 immediately replaces it. */
    transition(profile:Partial<WeatherProfile>,duration?:number):boolean;
    /** Explicit strike at a local-world point; omission uses the configured frame's ground anchor. */
    strike(position?:Vec3):boolean;
  }
  export const weather:{
    sample(point:Vec3):WeatherQuery|null;
    /** Presentation quality only; never modifies sampled wind or physical forces. */
    quality:0|1|2;
  };
  /** Effective rigid-body coefficients; asset is null for inline values. */
  export interface PhysicalMaterialInfo {asset:AssetId|null;friction:number;restitution:number}
  /** Copied local-chart light settings. Colour is linear and multiplied by intensity. */
  export interface LightSettings {
    kind:'point'|'spot'; enabled:boolean; color:Vec3; intensity:number; range:number;
    innerConeDegrees:number; outerConeDegrees:number; castsShadow:boolean; shadowPriority:number;
  }
  export interface BasicWaterSettings {
    enabled:boolean; halfExtents:Vec3; color:Vec3; flow:Vec3;
    waveAmplitude:number; wavelength:number; waveSpeed:number; opacity:number; density:number;
  }
  /** Optional Experimental Grid Water V2. Quantities are cubic metres. */
  export interface GridWaterState {
    quantity:number; initialQuantity:number; addedQuantity:number; removedQuantity:number;
    storedDisplacement:number; airMass:number; density:number; cellSize:number; cells:Vec3;
    simulationMs:number; solverMs:number; preparationMs:number; couplingMs:number; geometryBakes:number;
    pressureMs:number; pressureResidual:number; pressureIterations:number;
    bytes:number; paused:boolean; simulationSuspended:boolean; error:string;
    seaLevel:number|null; seaLevelMaximum:number|null; seaLevelControlled:boolean;
  }
  export class GridWater {
    constructor(id:EntityId); id:EntityId;
    readonly valid:boolean;
    readonly state:GridWaterState|null;
    /** fixedUpdate only. Request idle suspension. Bodies and water mutations still wake it. */
    setSimulationSuspended(suspended:boolean):boolean;
    /** fixedUpdate only. Coastal local level in metres, or null to restore the authored level; false for inland grids. */
    setSeaLevel(level:number|null):boolean;
    /** fixedUpdate only. Radius 0 uses the local default; momentum is kg m/s. */
    impulse(point:Vec3,momentum:Vec3,radius?:number):boolean;
    /** fixedUpdate only. Integrate a sinusoidal force (newtons) over dt. Phase is cycles at step start; dt <= period/2. */
    driveWave(point:Vec3,peakForce:Vec3,period:number,phase:number,dt:number,radius?:number):boolean;
    /** fixedUpdate only. Signed m3; returns the actually accepted signed quantity. */
    changeVolume(point:Vec3,cubicMetres:number,radius?:number):number;
  }
  /** Plain wrappers reacquire native state. Treat the writable ID as opaque. */
  export class Entity {
    readonly gridWater:GridWater|null;
    readonly basicWater:BasicWaterSettings|null;
    createBasicWater(settings:Partial<BasicWaterSettings> & {halfExtents:Vec3}):boolean;
    removeBasicWater():boolean;
    setBasicWater(settings:Partial<BasicWaterSettings>):boolean;
    readonly body2D:Body2DInfo|null;
    readonly light: LightSettings|null;
    /** Atomic patch. Invalid values/unknown keys throw; never creates a component. */
    setLight(settings:Partial<LightSettings>):boolean;
    readonly terrain:Terrain;
    readonly weather:Weather|null;
    readonly planetState:PlanetState;
    planetSample(absolute:Vec3):PlanetSample;
    preparePlanetCollision(absolute:Vec3):boolean;
    clearPlanetCollision():boolean;

    /** Local entity render gate; does not hide children or change simulation. */
    renderVisible:boolean;
    /** Detached settings for a native sprite, or null for other shapes. */
    readonly sprite:SpriteSettings|null;
    /** Atomic patch. Invalid values throw; non-sprites return false. Does not add collision. */
    setSprite(settings:Partial<SpriteSettings>):boolean;
    /** Last fixed sample. Read once per fixed callback for gameplay; snapshots are detached. */
    readonly spriteAnimation:SpriteAnimationInfo|null;
    /** Atomic playback patch. Explicit time seeks emit no markers. Unknown/missing content throws. */
    setSpriteAnimation(settings:Partial<SpritePlaybackSettings>):boolean;
    /** Independent Render component gate; throws when that component is absent. */
    rendererVisible:boolean;
    readonly modelParts: readonly ModelPart[] | null;
    setPartVisible(identity: string, visible: boolean): boolean;
    readonly collider:ColliderInfo|null;
    readonly sleeping:boolean;
    /** Null when the live entity has no available rigid body. */
    readonly physicalMaterial:PhysicalMaterialInfo|null;
    setPhysicalMaterial(asset?:AssetId|null,parameters?:{friction?:number;restitution?:number}):boolean;
    setSocket(target:Entity,joint:string,offset?:TransformPatch):boolean;
    setSocket(target:null|undefined):boolean;
    clearSocket():boolean;
    material(slot?:MaterialTarget):Material;
    readonly gravity:EntityGravity;
    constructor(id: string | number | bigint);
    id: EntityId;
    readonly valid: boolean;
    get transform(): Transform;
    /** Render-interpolated world pose in presentationUpdate; authoritative pose otherwise. */
    readonly presentedTransform: Transform;
    set transform(value: TransformPatch);
    readonly parent: Entity | null;
    readonly children: Entity[];
    setColliderEnabled(enabled: boolean): boolean;
    destroy(): boolean;
    hasTag(tag: string): boolean;
    addTag(tag: string): boolean;
    removeTag(tag: string): boolean;
    readonly classification: Classification;
    setCollisionFilter(settings:{layer?:string;mask?:string[]|null}):boolean;
    readonly animation: Animation | null;
    readonly navigation: NavigationAgent | null;
    readonly navigationObstacle: NavigationObstacleInfo | null;
    readonly navigationLink: NavigationLinkInfo | null;
    /** Edit an authored grid from authoritative fixedUpdate. Null erases the cell. */
    setTile(layer:string,x:number,y:number,frame:string|null,options?:{flipX?:boolean;flipY?:boolean}):boolean;
    setNavigationObstacle(settings:Partial<NavigationObstacleInfo>):boolean;
    setNavigationLink(settings:Partial<Omit<NavigationLinkInfo,"start"|"end">>):boolean;
    setNavigationEnabled(component: "agent" | "obstacle" | "link", enabled: boolean): boolean;
    readonly character: Character | null;
    readonly wheel: Wheel | null;
    readonly powertrain: Powertrain | null;
    readonly fracture:Fracture|null;
    readonly deformable: Deformable | null;
    readonly ragdoll: Ragdoll | null;
    readonly audio: AudioInfo | null;
    /** Rejects invalid values and unknown enumerable option names before native mutation. */
    setAudio(settings:AudioSettingsPatch):boolean;
    seekAudio(seconds:number):boolean;
    setAudioVelocity(velocity?:Vec3|null):boolean;
    playAudioOneShot(clip?:AssetId):boolean;
    setAudioEnabled(enabled: boolean): boolean;
    readonly camera: CameraInfo | null;
    scriptState(slot: string | number): JSONValue;
    applyForce(value: Vec3): void;
    /** Sustained world-space force in N at a world-space point in metres. */
    applyForceAtPoint(force: Vec3, point: Vec3): void;
    readonly centerOfMass: Vec3;
    applyImpulse(value: Vec3): void;
    /** World-space impulse (N s) at a world-space point (metres). */
    applyImpulseAtPoint(impulse: Vec3, point: Vec3): void;
    applyTorque(value: Vec3): void;
    readonly mass: number;
    readonly inertiaWorld: {x: Vec3; y: Vec3; z: Vec3};
    velocity: Vec3;
    angularVelocity: Vec3;
    readonly motionType: BodyMotionType | null;
    setMotionType(type:BodyMotionType,options?:MotionTypeOptions):boolean;
    /** 0 advances over the next physics interval; positive duration <=60 seconds. */
    moveKinematic(target:KinematicTarget,seconds?:number):boolean;
    /** Persistent world COM m/s and world rad/s; angular defaults to zero. */
    setKinematicVelocity(linear:Vec3,angular?:Vec3):boolean;
    stopKinematic():boolean;
    readonly kinematicMotion:KinematicMotion|null;
    /** Actual world contact-point velocity, including rotation about COM. */
    pointVelocity(point:Vec3):Vec3;
    playAudio(): boolean;
    stopAudio(): boolean;
    pauseAudio(): boolean;
    resumeAudio(): boolean;
    burst(count: number): boolean;
    readonly particles: ParticleSettings | null;
    setParticles(settings: ParticleSettingsPatch): boolean;
    readonly particleStats:ParticleRuntimeStats|null;
    /** Drains complete aggregated records only after successful JavaScript publication. */
    takeParticleImpacts():ParticleImpact[];
    controlParticles(command:ParticleControl):boolean;
    setCameraEnabled(enabled: boolean): boolean;
    setCameraTargetSize(width:number,height:number):boolean;
    setCameraProjection(range:CameraProjection):boolean;
    /** Secondary-camera settings. Null renderLayers restores all layers. */
    setCameraPresentation(settings:{fov?:number;updateEveryFrames?:number;renderLayers?:string[]|null;shadows?:boolean}):boolean;
  }
  /** Does not check existence; null for absent/falsy input or string "0". Use .valid. */
  export function entity(id: string | number | bigint | null | undefined): Entity | null;
  export interface OriginState {readonly pending:boolean;readonly revision:number;readonly error:string}
  export interface PlanetState {readonly radius:number;readonly center:Vec3;readonly leaves:number;readonly resident:number;readonly triangles:number;readonly colliders:number;readonly maximumPixelError:number;readonly prepareMs:number;readonly collisionMs:number;readonly collisionReady:boolean;readonly viewSettled:boolean;readonly budgetLimited:boolean;readonly error:string}
  export interface PlanetSample {readonly position:Vec3;readonly normal:Vec3;readonly height:number;readonly distance:number}
  export interface LightExposureOptions {
    maxSources?:number; maxLights?:number; maxOcclusionQueries?:number;
    sunOcclusionDistance?:number; normal?:Vec3; occlusionLayers?:string[]|null; ignored?:Entity[];
  }
  export interface LightExposure {
    readonly unit:"relative"; readonly color:Vec3; readonly relativeIlluminance:number;
    /** Null when the source scan budget cannot bound unexamined illumination. */
    readonly upperBound:number|null; readonly complete:boolean; readonly stale:boolean;
    readonly sampledAtSeconds:number; readonly ageSeconds:number;
    readonly sourcesExamined:number; readonly occlusionQueries:number; readonly unresolvedSources:number;
    readonly contributors:ReadonlyArray<{entityId:string;potential:Vec3;visible:Vec3;occlusionKnown:boolean;occluded:boolean}>;
  }
  export const world: {
    readCharacterMotion(ids: BigUint64Array, packed: Float64Array): boolean;
    setCharacterVelocities(ids: BigUint64Array, packed: Float64Array): boolean;
    setPoses(ids: EntityId[], packed: Float64Array): boolean;
    /** Absolute binary64 origin; all ordinary transform/query positions remain local. */
    readonly origin:Vec3;
    readonly originState:OriginState;
    toAbsolute(point:Vec3):Vec3;
    toLocal(absolute:Vec3):Vec3;
    /** Queue a 512-m quantized origin at the next authoritative boundary. Throws if unsupported. */
    requestOrigin(absolute:Vec3):boolean;
    entity: typeof entity;
    /** Current published simulation geometry; independent of camera, shadow quality and GPU readback. */
    lightExposure(position:Vec3,options?:LightExposureOptions):LightExposure;
    readonly appearance:Appearance;
    setAppearance(settings:Partial<AppearanceSettings>):boolean;
    resetAppearance():boolean;
    /** Omitted near/far members use 0.1/500 on each call, not the previous view. */
    setView(pose: TransformPatch, fov?: number, range?: Partial<CameraRange>): boolean;
    project(point:Vec3):ViewportPoint|null;
    /** Normalized viewport coordinates; null in letterbox or without a view. */
    unproject(point:Vec2):{origin:Vec3;direction:Vec3}|null;
    readonly viewport:{width:number;height:number};
    clearView(): boolean;
    readonly gridWaterRegions:Entity[];
    /** Greatest immersion from Basic Water or an opted-in fluid backend. Visual waves do not alter occupancy. */
    fluidSample(point: Vec3, up: Vec3, halfHeight: number, radius: number, tangent: Vec3): FluidSample;
    readonly viewRay: Ray | null;
    queryTags(required?: string[], excluded?: string[]): Entity[];
    spawnPrefab(asset: AssetId, transform?: TransformPatch, options?: PrefabSpawnOptions): Entity;
    /** Conservative broadphase candidates, not exact overlap results. */
    overlap(min: Vec3, max: Vec3, filter?: QueryFilter): Entity[];
  };
  export interface CharacterSettingsPatch {
    radius?: number; halfHeight?: number; offset?: Vec3;
    stepHeight?: number; supportDistance?: number; skin?: number; maxSlopeDegrees?: number;
    gravityScale?: number; reorientationDegreesPerSecond?: number;
    interactionMass?: number; maxPushImpulse?: number;
    collisionLayer?: string; collisionMask?: string[]; requiredTags?: string[]; excludedTags?: string[];
  }
  export interface CharacterState {
    velocity: Vec3; actualDisplacement: Vec3; supportNormal: Vec3; supportVelocity: Vec3;
    gravity: Vec3; up: Vec3; supported: boolean; collided: boolean;
    supportEntityId: EntityId; supportEntity: Entity | null;
  }
  export interface WheelCommandPatch {
    /** Signed torque in N m, held until replaced. */
    driveTorque?:number;
    /** Nonnegative braking torque in N m, held until replaced. */
    brakeTorque?:number;
    /** Steering around the mount's local +Y axis, in radians. */
    steeringAngle?:number;
  }
  export interface WheelSettingsPatch {
    friction?:number;springStiffness?:number;damping?:number;
    reboundRatio?:number;longitudinalStiffness?:number;lateralStiffness?:number;
    /** Torque = coefficient * normal load * radius. */
    rollingResistance?:number;
  }
  export interface WheelSettings {
    enabled:boolean;chassisId:EntityId;chassis:Entity|null;
    /** Stable rigid-fracture part key; chassis then identifies its owner. Empty uses an ordinary body. */
    part:string;
    /** Chassis-local mount (metres) and orientation; down -Y, axle +X, forward -Z. */
    mount:Vec3;orientation:Quat;
    radius:number;width:number;minLength:number;restLength:number;maxLength:number;
    /** N/m, N s/m, and kg m² respectively. */
    springStiffness:number;damping:number;spinInertia:number;
    beltSampleOffset:number;reboundRatio:number;longitudinalStiffness:number;lateralStiffness:number;
    friction:number;rollingResistance:number;
    collisionLayer:string|null;collisionMask:string[];requiredTags:string[];excludedTags:string[];
  }
  export interface WheelState {
    /** Whether a usable enabled dynamic chassis exists; wheel.enabled is independent. */
    available:boolean;contact:boolean;initialOverlap:boolean;
    sleeping:boolean;diagnostic:string;slipRatio:number;slipAngle:number;gripUtilization:number;
    contactEntityId:EntityId;contactEntity:Entity|null;
    /** Physical material and optional surface name of the contacted body. Both null on miss. */
    physicalMaterial:AssetId|null;surface:string|null;
    /** World-space contact witness, surface normal and ground point velocity. */
    point:Vec3;normal:Vec3;groundVelocity:Vec3;
    /** Authoritative world-space wheel pose, distinct from presentedTransform. */
    center:Vec3;rotation:Quat;
    length:number;normalForce:number;
    /** Absolute axle spin in rad/s; angle is visual spin relative to chassis, radians. */
    angularVelocity:number;angle:number;
    /** Slip velocities (m/s) and applied tangential impulses (N s). */
    longitudinalSlip:number;lateralSlip:number;longitudinalImpulse:number;lateralImpulse:number;
  }
  export class Wheel {
    constructor(id:EntityId);id:EntityId;
    readonly valid:boolean;
    get enabled():boolean;
    /** Mutations must run in fixedUpdate. */
    set enabled(value:boolean);
    readonly settings:WheelSettings;readonly state:WheelState;
    set(commands:WheelCommandPatch):boolean;
    configure(settings:WheelSettingsPatch):boolean;
  }
  export interface PowertrainShaftSettings {
    name:string;kind:'internal'|'wheel'|'body';
    /** Inertia/initial speed apply to internal rotors. Terminals use actual physical inertia/motion. */
    inertia:number;initialAngularVelocity:number;viscousDrag:number;
    /** Existing entity IDs; "0" means no target/bearing. */
    target:EntityId;bearing:EntityId;
    /** Canonical authored tuple; bearing-local, otherwise world-space. Wheel uses its own axle. */
    axis:[number,number,number];
  }
  export interface PowertrainSourceSettings {
    name:string;shaft:number;kind:'combustion'|'electric'|'custom';
    torqueCurve:[number,number][];maxTorque:number;maxPower:number;starterTorque:number;
  }
  export interface PowertrainConnection {
    /** Deformable owner entity identity, not a native body slot. */
    owner:EntityId;attachment:string;rootAttachment?:string;
    /** Opt in to cooked material group connectivity; requires rootAttachment. */
    groups?:boolean;
  }
  export interface PowertrainLinkSettings {
    name:string;kind:'gear'|'clutch'|'differential';
    input:number;output:number;outputB:number;
    /** output = ratio * input; differential average output = ratio * input. */
    ratio:number;maxTorque:number;
    /** Optional physical attachment/material-path prerequisite. */
    connection?:PowertrainConnection;
  }
  export interface PowertrainBrakeSettings {name:string;shaft:number;maxTorque:number;}
  export interface PowertrainSettings {
    version:1;enabled:boolean;shafts:PowertrainShaftSettings[];
    sources:PowertrainSourceSettings[];links:PowertrainLinkSettings[];brakes:PowertrainBrakeSettings[];
  }
  export interface PowertrainSourcePatch {
    name:string;input?:number;customTorque?:number;starter?:number;
  }
  export interface PowertrainLinkPatch {
    name:string;enabled?:boolean;engagement?:number;
    /** Signed output/input ratio; null restores the authored ratio. */
    ratio?:number|null;
  }
  export interface PowertrainBrakePatch {name:string;engagement?:number;}
  export interface PowertrainCommandPatch {
    sources?:PowertrainSourcePatch[];links?:PowertrainLinkPatch[];brakes?:PowertrainBrakePatch[];
  }
  export interface PowertrainState {
    available:boolean;converged:boolean;diagnostic:string;
    iterations:number;residual:number;kineticEnergy:number;constraintEnergyChange:number;
    shafts:{name:string;available:boolean;angularVelocity:number;rpm:number;angle:number;torque:number}[];
    sources:{name:string;torque:number}[];
    links:{name:string;active:boolean;connected:boolean;saturated:boolean;impulse:number;torque:number;slip:number}[];
    brakes:{name:string;torque:number}[];
  }
  export class Powertrain {
    constructor(id:EntityId);id:EntityId;
    readonly valid:boolean;
    get enabled():boolean;
    /** Mutations belong in fixedUpdate; disabling disconnects the network. */
    set enabled(value:boolean);
    readonly settings:PowertrainSettings;readonly state:PowertrainState;
    /** Atomic named patches; omitted controls retain their previous values. */
    set(commands:PowertrainCommandPatch):boolean;
  }
  export interface NavigationFilter {
    profile?: number | string; includeAreas?: string[]; excludeAreas?: string[];
    /** Traversal costs >= 1, keyed by project area name. */
    costs?: { [area: string]: number };
  }
  export interface NavigationLocation { position: Vec3; surfaceId: EntityId; surface: Entity | null; area: number }
  export interface NavigationCorner { position: Vec3; linkId: EntityId; link: Entity | null; linkEnd: Vec3 }
  export interface NavigationPath { status: "complete" | "partial" | "failed"; corners: NavigationCorner[]; distance: number; revision: number; areas: number[] }
  export interface NavigationAgentState {
    stopped: boolean; hasDestination: boolean; destination: Vec3; steering: Vec3;
    remainingDistance: number; reached: boolean; nextCorner: Vec3 | null;
    onLink: boolean; linkId: EntityId; link: Entity | null; linkEnd: Vec3;
    /** Agent path corners have native linkId, not the top-level path's link wrappers. */
    path: Omit<NavigationPath, "corners"> & { corners: Omit<NavigationCorner, "link">[] };
  }
  export interface NavigationAgentPatch extends NavigationFilter { speed?: number; arrival?: number; cornerDistance?: number; repathSeconds?: number; avoidance?: boolean }
  export interface NavigationObstacleInfo { enabled: boolean; cylinder: boolean; halfExtents: Vec3; radius: number; height: number; updateDistance: number }
  export interface NavigationLinkInfo { enabled: boolean; bidirectional: boolean; start: Vec3; end: Vec3; area: number; radius: number; localStart: Vec3; localEnd: Vec3 }
  export class NavigationAgent {
    constructor(id: EntityId);
    id: EntityId;
    readonly state: NavigationAgentState;
    set enabled(value: boolean);
    setDestination(point: Vec3): boolean;
    clear(): boolean;
    get stopped(): boolean;
    set stopped(value: boolean);
    readonly steering: Vec3;
    readonly remainingDistance: number;
    completeLink(): boolean;
    configure(settings: NavigationAgentPatch): boolean;
  }
  export const navigation: {
    sample(point: Vec3, range?: number, filter?: NavigationFilter): NavigationLocation | null;
    path(start: Vec3, end: Vec3, filter?: NavigationFilter): NavigationPath;
    raycast(start: Vec3, end: Vec3, filter?: NavigationFilter): NavigationLocation | null;
    readonly areas: {id: number; name: string}[];
    readonly profiles: {id: number; name: string; radius: number; height: number}[];
    readonly errors: {entityId: EntityId; message: string}[];
  };
  export interface DeformableMaterialOptions {
    density?:number;stretchCompliance?:number;shearCompliance?:number;bendCompliance?:number;volumeCompliance?:number;
    damping?:number;thickness?:number;friction?:number;airDrag?:number;airVelocity?:Vec3;
    yieldStrain?:number;plasticRate?:number;maximumPlasticStrain?:number;
  }
  export interface DeformableLocation {epoch:string;triangle:number;weights:Vec3;revision:number}
  export interface DeformableHit {point:Vec3;normal:Vec3;distance:number;location:DeformableLocation}
  export interface DeformableAttachmentState {
    group:string;enabled:boolean;released:boolean;active:boolean;
    part:string;tearWork:number;plasticWork:number;
    forceLimit:number;torqueLimit:number;
    /** Last substep actual reaction in world/simulation space: N and N m. */
    force:Vec3;moment:Vec3;
    /** Maximum signed resultant demand in the last evaluated step; partial on error. */
    peakForce:number;peakTorque:number;
  }
  export interface PanelMaterialOptions {stiffness?:number;yieldMoment?:number;hardening?:number}
  export interface PanelMaterialState {stiffness:number;yieldMoment:number;hardening:number;maximumPlasticAngle:number;plasticWork:number}
  export interface AttachmentFailureEvent {attachments:{group:string;cause:"explicit"|"force"|"torque"|"mount-tear"|"target-lost"}[]}
  export interface DeformableState {panel:PanelMaterialState|null;enabled:boolean;sleeping:boolean;error:string;mass:number;minimum:Vec3;maximum:Vec3;nodes:number;contacts:number;minimumJacobian:number;maximumStrain:number;groups:string[];attachments:DeformableAttachmentState[]}
  export interface DeformableAttachmentOptions {
    kind:'world'|'body'|'bone';target?:Entity;joint?:string;offset?:Vec3;
    /** Dynamic Body targets only. Zero/omitted = unlimited; N and N m. */
    part?:string;tearWork?:number;
    forceLimit?:number;torqueLimit?:number;
  }
  export interface FracturePartState {key:string;index:number;component:number|null;removed:boolean;entity:Entity|null;mass:number}
  export interface FractureInterfaceState {key:string;a:number;b:number;broken:boolean;cause:'physical'|'explicit'|null;tension:number;shear:number;material:boolean;connected:boolean;plasticTranslation:Vec3;plasticRotation:Vec3;plasticWork:number}
  export interface FractureState {revision:number;rigid:boolean;error:string;parts:FracturePartState[];interfaces:FractureInterfaceState[];tensileStrength:number;shearStrength:number}
  export interface FractureEvent {revision:number;interfaces:{key:string;cause:'physical'|'explicit'}[]}
  export class Fracture {
    constructor(id:EntityId,epoch:string);
    id:EntityId;epoch:string;
    readonly valid:boolean;readonly state:FractureState;
    release(interfaceKey:string,revision:number):boolean;
    remove(part:number,revision:number):boolean;
    force(part:number,value:Vec3):boolean;
    impulse(part:number,value:Vec3):boolean;
  }
  export class Deformable {
    constructor(id:EntityId,epoch:string);
    id:EntityId;epoch:string;
    readonly valid:boolean;readonly state:DeformableState;
    get enabled():boolean;set enabled(value:boolean);
    reset():boolean;force(value:Vec3,group?:string):boolean;impulse(value:Vec3,group?:string):boolean;
    impulseAt(location:DeformableLocation,value:Vec3):boolean;
    release(group:string):boolean;attach(group:string,options:DeformableAttachmentOptions):boolean;
    /** Edit an authored physical panel without clearing its permanent damage. Fixed callbacks only. */
    setPanelMaterial(options:PanelMaterialOptions):boolean;
    setMaterial(options:DeformableMaterialOptions):boolean;
    raycast(origin:Vec3,direction:Vec3,maximum:number):DeformableHit|null;
  }
  /** Terrain V2 landscape and excavation on a root unit-scale static body. */
  export interface TerrainStatus {
    readonly ready:boolean; readonly busy:boolean; readonly navigation:boolean;
    readonly revision:number; readonly samples:number; readonly triangles:number;
    /** Terrain V2 CPU payload estimate (paged samples/collision/navigation). Excludes allocator/driver overhead. */
    readonly bytes:number;
    readonly prepareMs:number; readonly publishMs:number; readonly error:string;
    readonly chunks:number; readonly volumeChunks:number; readonly pendingChunks:number;
    /** Independent native sample, exact collision and visual GPU caches. Byte budgets exclude bounded construction scratch and shared renderer materials. */
    readonly sourcePageBytes:number; readonly sourcePageBudget:number; readonly sourcePages:number;
    readonly collisionPageBytes:number; readonly collisionPageBudget:number; readonly collisionPages:number;
    readonly gpuPageBytes:number; readonly gpuPageBudget:number; readonly gpuPages:number;
    readonly sourceEvictions:number; readonly collisionEvictions:number; readonly gpuEvictions:number;
    readonly pagePrepareMs:number; readonly worstPagePrepareMs:number;
  }
  export interface TerrainBrushOptions {kind:"remove"|"add";radius:number;}
  export interface TerrainSurfaceBrushOptions {
    /** Discover the complete planar dab from the hit owner. Cannot be used with neighbour. */
    connected?:boolean;
    neighbour?:string;
    kind:"raise"|"lower"|"flatten"|"smooth"|"paint";
    radius:number; strength?:number; height?:number; layer?:0|1|2|3;
  }
  export class Terrain {
    /** Create or replace a road, planar T or planar crossroads, with explicit opt-in grading. */
    setRoad(points:(Vec3 & {bank?:number})[],width:number,options?:
      {junction?:never,landscape:EntityId,neighbour?:EntityId,shoulder?:number,clearance?:number} |
      {junction:"T"|"X",landscape?:never,neighbour?:never,shoulder?:never,clearance?:never} |
      {junction:"T"|"X",landscape:EntityId,neighbour?:EntityId,shoulder?:number,clearance?:number}):boolean;
    constructor(id:string);
    id:string;
    readonly state:TerrainStatus|null;
    /** V2 sampled landscape source JSON; physical chunks share the source with excavation. */
    createLandscape(source:string):boolean;
    /** Point is in the current simulation frame; radius is in metres. */
    brush(point:Vec3,options:TerrainBrushOptions):boolean;
    /** V2 surface raster; height is source-local metres. Paint leaves collision unchanged. */
    surfaceBrush(point:Vec3,options:TerrainSurfaceBrushOptions):boolean;
  }
  export class Character {
    /** Add WORLD-space metres for the next fixed step, through motor sweeps. Does not accumulate into velocity. */
    displace(displacement:Vec3):boolean;
    /** Fixed-step WORLD orientation intent, preserving velocity. Gravity reorientation remains authoritative. */
    orient(orientation:Quat):boolean;
    constructor(id: EntityId);
    id: EntityId;
    readonly state: CharacterState;
    get velocity(): Vec3;
    set velocity(value: Vec3);
    readonly supported: boolean;
    readonly supportNormal: Vec3;
    readonly supportVelocity: Vec3;
    readonly actualDisplacement: Vec3;
    readonly gravity: Vec3;
    readonly up: Vec3;
    /** Setter only in JS; reading returns undefined. TS cannot enforce write-only access. */
    set enabled(value: boolean);
    configure(settings: CharacterSettingsPatch): boolean;
    accelerate(value: Vec3): boolean;
    ignore(entities: Entity[]): boolean;
  }
  /**
   * M70 serializable configuration tuple, not an ordinary object Vec3.
   * configureIK/ikTargets and physical-mode placement require exactly three finite components.
   * Live transforms, physics/motor vectors and returned snapshots still use Vec3 objects.
   */
  export type PoseVector = [x: number, y: number, z: number];
  /** M70 configuration quaternion tuple in x,y,z,w order, not an object Quat. */
  export type PoseQuaternion = [x: number, y: number, z: number, w: number];
  export type PhysicalAnimationMode = "animation" | "partial" | "active" | "passive";
  export interface PhysicalAnimationRegion {
    id: string; joints: string[]; enabled?: boolean;
    /** N m / rad, default 30. */ stiffness?: number;
    /** N m s / rad, default 4. */ damping?: number;
    /** Magnitude cap in N m, default 20. */ maxTorque?: number;
    effortWeight?: number; poseWeight?: number;
  }
  export interface PhysicalAnimationSettings { enabled?: boolean; regions: PhysicalAnimationRegion[] }
  export interface PhysicalAnimationModeOptions {
    fade?: number; motorHandoff?: boolean; resumeMotor?: boolean; maxRecoveryDistance?: number;
    /** Explicit world placement uses M70 array tuples, not object TransformPatch fields. */
    placement?: {position: PoseVector; rotation: PoseQuaternion};
  }
  export interface PhysicalAnimationDrive {
    joint: string; region: string; angleError: number; torque: number;
    saturated: boolean; sleeping: boolean;
  }
  export interface PhysicalAnimationState {
    mode: PhysicalAnimationMode; pending: PhysicalAnimationMode | null;
    diagnostic: string; drives: PhysicalAnimationDrive[];
  }
  /** Explicit two-leg physical control; local authored axes, SI metres/seconds/N m. */
  export interface BalanceContactPatch { offset: Vec3 | [number,number,number]; normal: Vec3 | [number,number,number]; radius: number }
  export interface BalanceChain {
    upper: string; lower: string; foot: string;
    contactOffset: Vec3 | [number,number,number]; halfExtents: Vec3 | [number,number,number];
    normalAcceptance?: number; patches: BalanceContactPatch[];
  }
  export interface BalanceConfiguration {
    enabled?: boolean; visualize?: boolean; up?: Vec3 | [number,number,number]; forward?: Vec3 | [number,number,number];
    chains: [BalanceChain,BalanceChain];
    stiffness?: number; damping?: number; maxTorque?: number;
    positionResponse?: number; velocityResponse?: number; maximumLean?: number;
    legLeanFraction?: number; trunkLeanFraction?: number; plantedOrientationWeight?: number;
    standingHeight?: number; standingTolerance?: number; standingSpeed?: number;
    settleSeconds?: number; attemptSeconds?: number; referenceSeconds?: number; gravityCoherence?: number;
    stepTrigger?: number; stepReach?: number; stepHeight?: number; stepSeconds?: number; touchdownTolerance?: number;
    transferLoadFraction?: number; transferRadiusFraction?: number; transferSeconds?: number; maximumSteps?: number;
    /** Numeric M39 masks; planning excludes sensors and the whole articulation. */
    includeLayers?: number; excludeLayers?: number; requiredTags?: number; excludedTags?: number;
  }
  export interface BalanceOptions { stepping?: boolean; effort?: boolean; motorHandoff?: boolean }
  export interface BalanceState {
    task: 'none' | 'stand' | 'recover'; status: 'idle' | 'executing' | 'succeeded' | 'failed' | 'cancelled';
    pending: 'stand' | 'recover' | null; diagnostic: string; available: boolean;
    com: Vec3; velocity: Vec3; gravity: Vec3; up: Vec3;
    mass: number; height: number; upright: number; speed: number; saturated: number;
    elapsed: number; settled: number; referenceTime: number;
    supports: {entityId: EntityId;entity: Entity|null;point: Vec3;normal: Vec3;velocity: Vec3;loadImpulse: number;contacts: number}[];
    step: {foot: 0|1|null;time: number;lifted: boolean;landings: number;landing: Vec3|null};
  }
  export class Ragdoll {
    constructor(id: EntityId);
    id: EntityId;
    readonly active: boolean;
    enter(): boolean;
    leave(seconds?: number): boolean;
    /** Setter only; read is undefined. */
    set enabled(value: boolean);
    /** Opt in to external mapped-body M42 callbacks on owner scripts. Default false; not aggregate events. */
    receiveContactEvents: boolean;
    body(joint: string): Entity | null;
    contactImpulse(joint: string, support: Entity): number | null;
    configurePhysical(settings: PhysicalAnimationSettings | null): boolean;
    recoveryStatus(placement: {position: PoseVector; rotation: PoseQuaternion}):
      "ready" | "inactive" | "pending" | "blocked" | "no-gravity" | "misaligned" | "unsupported" | "steep";
    setMode(mode: PhysicalAnimationMode, options?: PhysicalAnimationModeOptions): boolean;
    readonly physicalState: PhysicalAnimationState;
    configureBalance(settings: BalanceConfiguration | null): boolean;
    requestBalance(task?: 'stand'|'recover', options?: BalanceOptions): boolean;
    cancelBalance(): boolean;
    readonly balanceState: BalanceState;
    /** Debug colliders/COM/support/planned foot; presentation only. */
    balanceDiagnostics: boolean;
  }
  export interface ClipInfo { name: string; duration: number; events:AnimationMarker[] }
  export interface AnimationLayerInfo { id: string; clip: string; weight: number; enabled: boolean; additive: boolean }
  export interface AnimationInfo {
    ready: boolean; playing: boolean; loop: boolean; speed: number; time: number; clip: string;
    clips: ClipInfo[]; transitioning: boolean; transitionFraction: number; error: string;
    joints: string[]; layers: AnimationLayerInfo[];
  }
  export interface AnimationLayerPatch {
    clip?: string; referenceClip?: string; weight?: number; speed?: number; time?: number;
    referenceTime?: number; enabled?: boolean; additive?: boolean; mask?: string[];
  }
  /** Legacy position-only two-bone IK. World target/pole are object Vec3; no orientation field. */
  export interface LimbIKPatch {root?:string;middle?:string;end?:string;target?:Vec3;pole?:Vec3;weight?:number;enabled?:boolean;order?:number}
  export interface FullBodyIKChain { id: string; joints: string[] }
  export interface FullBodyIKJointLimit {
    joint: string; frame?: PoseQuaternion;
    /** Radians in the declared local rotation-vector frame. */
    min?: PoseVector; max?: PoseVector; preferred?: PoseVector;
    preferenceWeight?: number;
  }
  export interface FullBodyIKTarget {
    id: string; chain: string; enabled?: boolean; space?: "model" | "world";
    /** M70 array tuples in the selected space; orientation participates only when weighted. */
    position?: PoseVector; orientation?: PoseQuaternion;
    positionWeight?: number; orientationWeight?: number;
    /** Effector-local contact frame. */ offset?: PoseVector; frame?: PoseQuaternion;
  }
  export interface FullBodyIKSettings {
    bodyRoot: string; chains: FullBodyIKChain[]; enabled?: boolean; rootRotation?: boolean;
    rootMin?: PoseVector; rootMax?: PoseVector; spine?: string[];
    limits?: FullBodyIKJointLimit[]; targets?: FullBodyIKTarget[];
    iterations?: number; damping?: number;
    positionTolerance?: number; orientationTolerance?: number; orientationScale?: number;
    maxAngularStep?: number; maxTranslationStep?: number;
  }
  export interface FullBodyIKResidual {
    id: string; status: "disabled" | "reached" | "limited";
    positionError: number; orientationError: number;
    /** Model-space contact frame, not a body/collision result. */
    actualPosition: Vec3; actualOrientation: Quat;
  }
  export interface FullBodyIKStatus {
    /** Skeletal asset availability; does not mean an IK solve has run this tick. */
    ready: boolean; enabled: boolean; diagnostic: string;
    converged: boolean; iterations: number; solveMicroseconds: number;
    /** Detached snapshot objects; convert explicitly to tuples when resubmitting configuration. */
    rootCorrection: Vec3;
    /** Last actual solve residuals. May be empty after configuration/cold restore until a fixed solve publishes them. */
    targets: FullBodyIKResidual[];
  }
  export interface AnimationMarker {id:string;name:string;time:number;data:string}
  export interface AnimationMarkerHit extends AnimationMarker {clip:string;source:string;weight:number;reverse:boolean}
  export interface AnimationSample {motion:RootMotionDelta;events:AnimationMarkerHit[];overflow:boolean}
  export interface RootMotionDelta {translation:Vec3;rotation:Quat}
  export class Animation {
    /** fixedUpdate only, 0 < seconds <= 1, once per tick. Pauses automatic playback; returns this step's blended model-local root delta and crossed markers. */
    advance(seconds:number):AnimationSample;
    /** Detached last evaluated fixed sample; held-clock intervals are empty. Not an event queue. */
    readonly sample:AnimationSample;
    /** Independent clip interval in model-local motion space; never moves physics implicitly. */
    rootMotion(clip: string, from: number, to: number, loop?: boolean): RootMotion | null;
    constructor(entityId: EntityId);
    entityId: EntityId;
    readonly info: AnimationInfo;
    readonly clips: ClipInfo[];
    readonly playing: boolean;
    readonly time: number;
    speed: number;
    loop: boolean;
    play(clip?: string): boolean;
    pause(): boolean;
    resume(): boolean;
    stop(): boolean;
    seek(time: number): boolean;
    crossFade(clip: string, seconds?: number): boolean;
    readonly layers: AnimationLayerInfo[];
    layer(id: string, settings: AnimationLayerPatch): boolean;
    removeLayer(id: string): boolean;
    jointTransform(key:string,space?:"local"|"model"|"world",presented?:boolean):Transform|null;
    limb(id:string,settings:LimbIKPatch):boolean;
    removeLimb(id:string):boolean;
    configureIK(settings: FullBodyIKSettings | null): boolean;
    ikTargets(targets: FullBodyIKTarget[]): boolean;
    readonly ikStatus: FullBodyIKStatus;
  }
  export interface JointState { active: boolean; enabled: boolean; coordinate: number; motorImpulse: number; type: 0 | 1 | 2 | 3 | 4 | 5 }
  export interface JointConfiguration {type?:"fixed"|"hinge"|"ball"|"slider"|"pin2d"|"weld2d";anchorA?:Vec3;anchorB?:Vec3;frameA?:Quat;frameB?:Quat;enabled?:boolean;limits?:boolean;motor?:boolean;spring?:boolean;lower?:number;upper?:number;speed?:number;maxForce?:number;rest?:number;stiffness?:number;damping?:number;rotationalResistance?:number}
  export class Joint {
    constructor(id: string | number | bigint);
    id: string;
    readonly valid: boolean;
    readonly state: JointState;
    configure(settings:JointConfiguration):boolean;
    destroy():boolean;
    setEnabled(enabled: boolean): boolean;
    setLimits(lower: number, upper: number, limits?: boolean): boolean;
    setMotor(speed: number, maxForce: number, motor?: boolean): boolean;
    setSpring(rest: number, stiffness: number, damping: number, spring?: boolean): boolean;
  }
  export type Shape2D = {kind:"circle";radius:number}|{kind:"box";halfExtents:{x:number;y:number}}|
    {kind:"capsule";radius:number;halfHeight:number}|{kind:"convex";vertices:{x:number;y:number}[]};
  export interface Body2DInfo {kind:"circle"|"box"|"capsule"|"convex"|"chain";radius:number;vertices:{x:number;y:number}[];lockRotation:boolean;oneWay:boolean;normal:Vec3}
  export type OverlapShape = {kind:"box";halfExtents:Vec3}
    | {kind:"sphere";radius:number} | {kind:"capsule"|"cylinder";radius:number;halfHeight:number};
  export interface ShapeOverlapResult {
    hits:{bodyId:number;entityId:EntityId;entity:Entity|null}[];
    truncated:boolean;
  }
  export const physics: {
    makeDynamic(ids: EntityId[]): boolean;
    overlapShape(shape:OverlapShape,pose:CastPose,limit?:number,filter?:QueryFilter):ShapeOverlapResult;
    /** Native fixed-orientation planar cast. A zero-radius circle is a point ray. Never queries spatial bodies. */
    cast2D(shape:Shape2D,pose:CastPose,direction:Vec3,maximum:number,filter?:QueryFilter):CastHit|null;
    gravity(point:Vec3):Vec3;
    createJoint(owner:Entity,settings:JointConfiguration & {bodyA:Entity;bodyB?:Entity|null}):Joint;
    closestPoint(point:Vec3,maximum:number,filter?:QueryFilter):ClosestPointHit|null;
    joint(owner: Entity): Joint | null;
    raycast(origin: Vec3, direction: Vec3, maximum: number, filter?: QueryFilter): CastHit | null;
    /** Synchronous, ordered nearest hits; at most 256 requests, one native bridge crossing. */
    raycastMany(rays: RaycastRequest[], filter?: QueryFilter): (CastHit | null)[];
    sphereCast(origin: Vec3, radius: number, direction: Vec3, maximum: number, filter?: QueryFilter): CastHit | null;
    sphereCastMany(casts: SphereCastRequest[], filter?: QueryFilter): (CastHit | null)[];
    cylinderCast(pose: CastPose, radius: number, halfHeight: number, direction: Vec3, maximum: number, filter?: QueryFilter): CastHit | null;
    capsuleCast(pose: CastPose, radius: number, halfHeight: number, direction: Vec3, maximum: number, filter?: QueryFilter): CastHit | null;
    capsuleCastMany(casts: CapsuleCastRequest[], filter?: QueryFilter): (CastHit | null)[];
    boxCast(pose: CastPose, halfExtents: Vec3, direction: Vec3, maximum: number, filter?: QueryFilter): CastHit | null;
  };
  /** Opaque request token; only valid in the requesting played-world session. */
  export type RegionRequest = string;
  export interface RegionStatus { id:string;state:"unloaded"|"preparing"|"prepared"|"installing"|"active"|"unloading"|"cancelled"|"failed"|"blocked";error:string;pins:string[];visualReady:boolean;entities:number;installed:number;bytes:number;retained:number;demands:number;preparationMs:number;integrationMs:number;largestUnitMs:number;loadMs:number }
  export interface StreamingStats {active:number;pending:number;pendingBytes:number;liveBytes:number;retainedBytes:number;resourceResidentBytes:number;resourceCacheBudget:number;integrationMs:number;largestUnitMs:number}
  export const scenes: {
    readonly regions:RegionStatus[];
    readonly streamingStats:StreamingStats;
    requestRegion(name:string,options?:{preload?:boolean}):RegionRequest;
    regionStatus(token:RegionRequest):RegionStatus|null;
    activateRegion(token:RegionRequest):boolean;
    releaseRegion(token:RegionRequest):boolean;
    unloadRegion(name:string):boolean;
    owner(entity:Entity):string;
    resolveRegionEntity(name:string,local:string|number):Entity|null;
    pinRegion(name:string,reason:string,pin?:boolean):boolean;
    adopt(entity:Entity,name?:string):boolean;
    setInterest(name:string,position:Vec3,options:{load:number;retain:number;priority?:number}):boolean;
    removeInterest(name:string):void;
    readonly current: string;
    readonly registered: string[];
    load(name: string): boolean;
    reload(): boolean;
  };
  export interface NumberOptions { minimumFraction?: number; maximumFraction?: number; grouping?: boolean }
  export const localization: {
    readonly locale: string;
    readonly available: string[];
    readonly revision: number;
    readonly direction: "ltr" | "rtl";
    /** True means request queued. Current locale/revision change only after all resources validate. */
    setLocale(locale: string): boolean;
    format(key: string, args?: Record<string, string | number>): string;
    number(value: number, options?: NumberOptions): string;
    reload(): void;
  };
  export const session: { get(key: string): JSONValue; set(key: string, value: JSONValue): void; delete(key: string): void };
  export interface NormalizedViewport {x:number;y:number;width:number;height:number}
  export interface InputDeviceInfo {id:string;kind:'keyboard'|'mouse'|'touch'|'gamepad';name:string;connected:boolean}
  /** Same ordinary project input entries. Required scale/deadzone match the authoring parser. */
  export interface PlayerInputEntry {name:string;axis:boolean;vector?:boolean;bindings:{control:string;scale:number;deadzone:number;scaleY?:number;circular?:boolean}[]}
  export interface DeviceAssignment {controls?:string[];region?:NormalizedViewport}
  export class PlayerInput {
    constructor(id:string); id:string;
    held(name:string):boolean; pressed(name:string):boolean; released(name:string):boolean;
    axis(name:string):number; vector(name:string):InputVector; stick(side:StickSide):InputVector;
    readonly touches:readonly TouchContact[]; readonly pointer:PointerSnapshot;
  }
  export class LocalPlayer {
    constructor(id:string); id:string;
    readonly valid:boolean; readonly name:string; readonly devices:string[]; readonly input:PlayerInput;
    get entity():Entity|null; set entity(value:Entity|null);
    get viewport():NormalizedViewport; set viewport(value:NormalizedViewport);
    readonly viewError:string;
    project(point:Vec3):ViewportPoint|null;
    ray(point?:InputVector):{origin:Vec3;direction:Vec3}|null;
    assign(device:string,options?:DeviceAssignment):boolean;
    unassign(device:string):boolean;setInputMap(map:PlayerInputEntry[]):boolean;
    setView(pose:TransformPatch,fov?:number,range?:Partial<CameraRange>):boolean;
    clearView():boolean;leave():boolean;
  }
  export const players: {
    create(name?:string,map?:PlayerInputEntry[]|null):LocalPlayer;
    get(id:string):LocalPlayer|null;
    readonly list:LocalPlayer[];readonly devices:InputDeviceInfo[];
  };

  export type NetworkMode = "offline" | "host" | "client";
  export type NetworkStatus = "offline" | "starting" | "listening" | "connecting" | "connected" | "disconnected";
  export interface NetworkHostOptions {
    /** Numeric IPv4, default 0.0.0.0; use loopback for a local-only host. */
    address?:string;
    /** Default 27999; zero asks the host OS for an ephemeral port. */
    port?:number;
    name?:string;
    /** Remote identities/reservations, 1..24; default 4. Higher capacities are opt-in. */
    maxPeers?:number;
    /** Authoritative snapshots per simulated second, 1..30; default 20. */
    snapshotHz?:number;
    /** At most 32 project logical scalar action/axis names (not paired vectors). */
    controls?:string[];
  }
  export interface NetworkJoinOptions {address?:string;port?:number;name?:string}
  export interface NetworkLaunch {mode:""|"host"|"join";address:string;port:number;dedicated:boolean}
  export interface NetworkPeer {id:string;name:string;connected:boolean;player:LocalPlayer|null}
  /** Detached counters; byte counts include framing, snapshotAge is seconds. */
  export interface NetworkStats {
    bytesSent:number;bytesReceived:number;framesSent:number;framesReceived:number;
    backpressure:number;coalesced:number;rejected:number;snapshots:number;
    snapshotAge:number;entities:number;peers:number;
  }
  /** Wrapper only; constructing it does not register an entity or grant authority. */
  export class NetworkEntity {
    constructor(id:string,generation:number);
    id:string;generation:number;
    readonly valid:boolean;
    readonly entity:Entity;
    /** Host-only assignment: "host", a current peer ID, or "" for unassigned. */
    owner:string;
    /** Copied plain JSON, at most 1024 UTF-8 bytes; writes require host authority. */
    state:JSONValue;
    /** Host-only removal from replication, not entity destruction. */
    forget():boolean;
  }
  export const network: {
    host(options?:NetworkHostOptions):boolean;
    join(options?:NetworkJoinOptions):boolean;
    close():void;
    replicate(entity:Entity,options?:{owner?:string;state?:JSONValue}):NetworkEntity;
    /** Connected client only. Declared finite axes [-1,1], actions exactly 0 or 1. */
    sendInput(values:Record<string,number>):boolean;
    /** Host observation; unknown/disconnected/stale peers return {}. */
    input(peerId:string):Record<string,number>;
    /** Absolute double-position metres, NOT local-world coordinates. Radius 1..1e9 m. */
    setInterest(absolutePosition:Vec3,radius:number):boolean;
    readonly mode:NetworkMode;readonly status:NetworkStatus;readonly error:string;
    readonly peerId:string;readonly port:number;readonly launch:NetworkLaunch;
    readonly stats:NetworkStats;readonly peers:NetworkPeer[];readonly entities:NetworkEntity[];
  };

  export type StickSide = "left" | "right";
  export interface InputVector { x: number; y: number }
  /** Copied backend observation: receipt time in monotonic seconds, not simulation time. */
  export interface StickSample extends InputVector { sequence: number; time: number }
  export interface StickHistory {
    samples: StickSample[];
    /** Global observation cursor, including observations of the other stick. */
    sequence: number;
    /** Cursor predates a reset; discard recognizer state instead of treating the gap as motion. */
    reset: boolean;
    /** Requested side has dropped observations; returned history is incomplete. */
    overflow: boolean;
    capacity: 128;
  }
  /** Active contacts in normalized top-left window coordinates, bounded to ten. */
  export interface TouchContact { readonly id:number; readonly x:number; readonly y:number; readonly pressure:number; }
  export interface PointerSnapshot { readonly x:number; readonly y:number; readonly down:boolean; }
  export interface RumbleOptions {
    /** Gamepad low-frequency motor strength in 0..1. Defaults to zero. */
    low?: number;
    /** Gamepad high-frequency motor strength in 0..1. Defaults to zero. */
    high?: number;
    /** Pulse duration in (0,5] seconds. */
    seconds: number;
    /** Auto uses the selected pad, then the Android phone if available. */
    device?: 'auto' | 'gamepad' | 'phone';
    /** Connected local-multiplayer gamepad device token. Requires device: 'gamepad'. */
    gamepad?: string;
  }
  export const input: {
    readonly canRumble: Readonly<{gamepad:boolean;phone:boolean}>;
    rumble(options: RumbleOptions): boolean;
    /** Cancel outstanding local pulses. */
    stopRumble(): void;
    /** Detached copy of the active main input map; local players use their own setInputMap. */
    getBindings(): PlayerInputEntry[];
    /** Rebind existing logical names/types at next input frame; null restores project defaults. */
    setBindings(map: PlayerInputEntry[] | null): boolean;
    readonly touches: readonly TouchContact[];
    /** Latest Android accelerometer sample in screen axes (m/s²), or null. */
    readonly tilt: Readonly<Vec3> | null;
    /** Opt in or out of the physical device's accelerometer. */
    setTiltEnabled(enabled: boolean): void;
    readonly pointer: PointerSnapshot;
    pointerCapture: boolean;
    held(name: string): boolean; pressed(name: string): boolean; released(name: string): boolean; axis(name: string): number;
    /** Raw normalized components, before Judas processing. X right+, Y down+; no unit-circle clamp. */
    stick(side: StickSide): InputVector;
    /** Net raw movement observed during the latest render pump, independent of fixed-step count. */
    stickDelta(side: StickSide): InputVector;
    /** Processed named paired binding, or neutral if absent/consumed. */
    vector(name: string): InputVector;
    /** Non-destructive ordered snapshot; cursor must be a nonnegative safe integer. */
    stickSamples(side: StickSide, afterSequence?: number): StickHistory;
  };
  export const time: { readonly elapsed: number; readonly delta: number; readonly fixed: boolean };
  export const console: { log(...args: unknown[]): void };
  export interface UIListItem {id:string;text:string;enabled?:boolean}
  /** Engine-owned capture format; preserve unchanged and pass to restoreState. */
  export interface UIState {version:1;[key:string]:unknown}
  export interface UIAccessibleElement {id:string;role:"group"|"text"|"image"|"button"|"slider"|"toggle"|"textbox"|"scroll"|"list";label:string;description:string;focused:boolean;value:number;text?:string;selectedIndex?:number}
  export interface UIControlOptions {dragType?:string;dropType?:string;placeholder?:string;accessibleLabel?:string;description?:string;readOnly?:boolean;maxBytes?:number;fontSize?:number;rowHeight?:number;background?:{r:number;g:number;b:number;a:number};color?:{r:number;g:number;b:number;a:number};focusColor?:{r:number;g:number;b:number;a:number}}
  export interface WorldMapPosition { x: number; z: number }
  export interface WorldMapRegion {
    min: WorldMapPosition; max: WorldMapPosition; orientation?: 0 | 1 | 2 | 3;
  }
  export interface WorldMapView {
    center?: WorldMapPosition; width?: number; height?: number; zoom?: number;
    heading?: number; circular?: boolean;
  }
  export class WorldMap {
    constructor(image: UIElement, region: WorldMapRegion);
    setView(options?: WorldMapView): void;
    worldToMap(position: WorldMapPosition): {x: number; y: number; visible: boolean};
    mapToWorld(position: {x: number; y: number}): WorldMapPosition;
    placeMarker(marker: UIElement, position: WorldMapPosition): boolean;
    detach(): void;
  }
  export class UIElement {
    constructor(handle: number, id: string);
    handle: number;
    id: string;
    scroll:{x:number;y:number};
    /** Extended grapheme indices, not JS UTF-16 offsets. */
    selection:{anchor:number;caret:number};
    selectedIndex:number;
    setItems(items:UIListItem[]):void;
    configure(options:UIControlOptions):void;
    setPreviewCamera(camera:Entity|null):void;
    readonly fontSize:number;
    readonly layout:UIElementLayout;
    setLayout(patch:Partial<UIElementLayout>):UIElementLayout;
    /** Labels preserve length-bearing UTF-8 including NUL; TextInput rejects NUL/line breaks and over-capacity values atomically. */
    text: string;
    /** Assigning text clears an authored textKey. Assigning textKey restores localization binding. */
    textKey: string;
    font: AssetId;
    direction: "auto" | "ltr" | "rtl";
    /** Empty on legacy numeric alignment; writes must use a named value. */
    get textAlignment(): "" | "left" | "right" | "center" | "start" | "end";
    set textAlignment(value: "left" | "right" | "center" | "start" | "end");
    visible: boolean;
    enabled: boolean;
    value: number;
    texture: AssetId;
  }
  export interface UIDragState {sourceDocument:string;sourceElement:string;dragType:string;targetDocument:string;targetElement:string;position:{x:number;y:number};keyboard:boolean}
  export class UIDocument {
    readonly drag:UIDragState|null;
    beginDrag(id:string):void;
    cancelDrag():void;
    referenceSize:{x:number;y:number};
    readonly focused:string;
    focus(id:string|null):void;
    scale:number;
    captureState():UIState;
    restoreState(state:UIState):void;
    readonly accessibility:UIAccessibleElement[];
    get player():LocalPlayer|null; set player(value:LocalPlayer|null);
    constructor(handle: number);
    handle: number;
    get(id: string): UIElement;
    visible: boolean;
    enabled: boolean;
    modal: boolean;
    show(): void;
    hide(): void;
    unload(): void;
  }
  export const ui: {
    get(name: string): UIDocument | null;
    load(asset: AssetId, name: string): UIDocument;
    quit(): void;
  };
  export interface UIEvent { document: string; element: string; type: "click" | "change" | "focus" | "back" | "submit" | "dragStart" | "dragOver" | "drop" | "dragEnd" | "dragCancel"; sourceDocument:string;sourceElement:string;dragType:string;targetDocument:string;targetElement:string;position:{x:number;y:number}; value: number; playerId: string|null; text:string; item:string }
  export interface ContactEvent { other: Entity | null; point: Vec3; normal: Vec3; relativeVelocity: Vec3; physicalMaterial:AssetId|null; normalImpulse: number | null; selfBody: Entity | null; selfJoint: string | null; otherArticulation: Entity | null; otherJoint: string | null }
  export type ScriptProperties = Record<string, number | boolean | string | Entity | null>;
  /** Authored defaults; entity references become Entity|null in ScriptContext.properties. */
  export type PropertySchema = Record<string, (
    { type: "number"; default?: number } | { type: "boolean"; default?: boolean } |
    { type: "string"; default?: string } | { type: "entity"; default?: {entity:EntityId} | null }
  ) & {
    /** Same-name data cell in Editor Play. Use false for construction-only settings. */
    live?: "instance" | "properties" | "state" | false;
    /** Exclude this setting from per-instance live editing. */
    static?: boolean;
  }>;
  export type GraphicsBackend = "opengl" | "vulkan";
  export type GraphicsPreset = "low" | "medium" | "high" | "veryHigh" | "ultra";
  export interface GraphicsQuality {
    shadowResolution: 256 | 512 | 768 | 1024 | 1536;
    directionalShadowResolution: GraphicsQuality["shadowResolution"];
    localShadowResolution: GraphicsQuality["shadowResolution"];
    directionalCascades: 1 | 2 | 3;
    shadowDistanceScale: number;
    shadowFilter: "fast" | "soft";
    meshLodBias: number;
    weather: "authored" | "low" | "high";
    localShadowBudget: number;
    renderScale: 0.5 | 0.67 | 0.75 | 0.85 | 1;
    heightfieldLodBias: number;
    decorativeDensity: number;
    decorativeDistanceScale: number;
    planetLodBias: number;
    optionalParticleDensity: number;
    waterReflectionSteps: number;
    caveDetailNormals: boolean;
    waterSurfaceLodBias: -1 | 0 | 1;
    materialAnisotropy: 1 | 2 | 4 | 8 | 16;
  }
  export interface GraphicsQualityState {
    independentShadowResolutions: boolean;
    shadowStorageBytes: number;
    preset: GraphicsPreset | "custom";
    effective: GraphicsQuality;
    pending: GraphicsQuality | null;
    mainView: {width: number; height: number} | null;
    presets: Partial<Record<GraphicsPreset, GraphicsQuality>>;
    choices: {
      shadowResolution: GraphicsQuality["shadowResolution"][];
      directionalShadowResolution: GraphicsQuality["shadowResolution"][];
      localShadowResolution: GraphicsQuality["shadowResolution"][];
      directionalCascades: GraphicsQuality["directionalCascades"][];
      shadowDistanceScale: {min: number; max: number};
      shadowFilter: GraphicsQuality["shadowFilter"][];
      meshLodBias: {min: number; max: number};
      weather: GraphicsQuality["weather"][];
      localShadowBudget: {min: number; max: number};
      renderScale: GraphicsQuality["renderScale"][];
      heightfieldLodBias: {min: number; max: number};
      decorativeDensity: {min: number; max: number};
      decorativeDistanceScale: {min: number; max: number};
      planetLodBias: {min: number; max: number};
      optionalParticleDensity: {min: number; max: number};
      waterReflectionSteps: {min: number; max: number};
      caveDetailNormals: boolean[];
      waterSurfaceLodBias: GraphicsQuality["waterSurfaceLodBias"][];
      materialAnisotropy: GraphicsQuality["materialAnisotropy"][];
    };
  }
  export type DisplayPreview = {fullscreen: true} | {fullscreen: false; width: number; height: number};
  export interface VideoSettingsPatch {
    vsync?: boolean;
    fpsCap?: number;
    shadows?: boolean;
    localShadowBudget?: number;
    backend?: GraphicsBackend;
  }
  export interface GameSettingsState {
    width: number; height: number; fullscreen: boolean;
    resolutions: {width: number; height: number}[];
    displayModes: ("windowed" | "borderless")[];
    vsync: boolean | null; vsyncRequested: boolean | null; canDisableVSync: boolean | null;
    fpsCap: number; shadows: boolean; localShadowBudget: number;
    quality: GraphicsQualityState | null;
    qualityError: string;
    activeBackend: GraphicsBackend; requestedBackend: GraphicsBackend;
    backends: {name: GraphicsBackend; status: "active" | "candidate" | "failed"}[];
    restartRequired: boolean;
    liveBackendSwitch: boolean;
    backendTransition: "idle" | "pending" | "active" | "failed" | "completed" | "recovered";
    desktop: boolean; persistent: boolean;
    displayLocked: boolean; shadowsLocked: boolean; backendLocked: boolean;
    displayPending: boolean; displayPreview: boolean; displayPreviewSeconds: number;
    displayError: string; loadError: string; startupError: string; backendError: string;
  }
  export const settings: {
    read(): GameSettingsState | null;
    applyVideo(patch: VideoSettingsPatch): boolean;
    /** Queues a live preset, default reset or partial quality update at the end of the frame. */
    applyQuality(quality: GraphicsPreset | "default" | Partial<GraphicsQuality>): boolean;
    switchBackend(backend: GraphicsBackend): boolean;
    previewDisplay(display: DisplayPreview): boolean;
    confirmDisplay(): boolean;
    revertDisplay(): boolean;
    readGame(): {[key: string]: JSONValue} | null;
    setGame(values: {[key: string]: JSONValue}): boolean;
    save(): boolean;
    /** Writes defaults for the next launch. The live session keeps its current choices. */
    resetSaved(): boolean;
  };
  export type DocumentStart = { state: "pending" | "busy" | "inactive" | "unavailable" };
  export type DocumentCreateStart = DocumentStart
    | { state: "invalidArgument" | "invalidTitle" | "invalidUtf8" | "tooLarge" };
  export type DocumentResult =
    | { state: "written"; bytes: number }
    | { state: "writeDenied" | "writeFailed" }
    | { state: "ready"; text: string; bytes: number }
    | { state: "idle" | "pending" | "cancelled" | "invalidUri" | "tooLarge" | "invalidUtf8" | "error" | "unavailable" | "inactive" };
  export const documents: {
    createText(text: string, title?: string): DocumentCreateStart;
    openText(): DocumentStart;
    take(): DocumentResult;
  };
  export type PermissionName = "location" | "camera" | "microphone" | "notifications" | "internet" | "vibrate";
  export type AccessState = "unavailable" | "undeclared" | "notRequested" | "pending" | "granted" | "denied" | "revoked";
  export interface PermissionStatus {
    readonly state: AccessState;
    readonly precision: "none" | "approximate" | "precise";
  }
  export const permissions: {
    status(name: PermissionName): PermissionStatus;
    request(name: PermissionName): PermissionStatus;
  };
  export interface NotificationStatus {
    readonly state: AccessState | "unsupported" | "inactive" | "blocked" | "disabled" |
      "enabled" | "submitted" | "cancelled" | "throttled" | "invalid";
  }
  export const notifications: {
    enable(): NotificationStatus;
    status(): NotificationStatus;
    disable(): NotificationStatus;
    show(id: number, title: string, body: string): NotificationStatus;
    cancel(id: number): NotificationStatus;
  };
  export type PhotoStatus = Exclude<AccessState, "granted"> | "inactive" | "busy";
  export const photo: {
    capture(): { readonly state: PhotoStatus };
    read(): { readonly state: "idle" | "pending" | "cancelled" | "invalid" | "inactive" | "unavailable" | "revoked" }
      | { readonly state: "ready"; readonly width: 16; readonly height: 16; readonly rgb: readonly number[] };
  };
  export type MicrophoneReading =
    | { readonly state: "ready"; readonly rms: number }
    | { readonly state: Exclude<AccessState, "granted"> | "inactive" | "confirming" |
        "listening" | "stopped" | "expired" | "unsupported" | "error" };
  export const microphone: {
    offer(): MicrophoneReading;
    read(): MicrophoneReading;
    stop(): MicrophoneReading;
  };
  export interface GPSPosition {
    readonly latitude: number;
    readonly longitude: number;
    readonly accuracy: number;
    readonly ageMs: number;
    readonly sampleMs: number;
  }
  export type GPSReading = {
    readonly sessionMs?: number;
    readonly satellitesSeen?: number;
    readonly satellitesUsed?: number;
    /** Optional Android estimate for display. Only state "ready" supplies a GPS fix. */
    readonly estimate?: GPSPosition & { readonly provider: "fused" | "network" };
  } & (
    | (GPSPosition & { readonly state: "ready" })
    | { readonly state: Exclude<AccessState, "granted"> | "inactive" | "disabled" | "listening" |
        "stale" | "approximate" | "invalid" });
  export const gps: {
    start(options?: { estimates?: boolean }): GPSReading;
    read(): GPSReading;
    stop(): GPSReading;
  };
  export interface SaveOptions {
    name?: string; metadata?: { [key: string]: JSONValue } | JSONValue[];
    /** Required in Progress only. A bounded JSON object. */
    progress?: { [key: string]: JSONValue };
  }
  export interface SaveLoadOptions { migrate?: boolean }
  export interface SaveSlot {
    readonly id: string; readonly name: string; readonly scene: string; readonly timestamp: number;
    readonly metadata: JSONValue; readonly status: "compatible" | "incompatible" | "corrupt";
    readonly error: string; readonly recovered: boolean;
    readonly content:string; readonly compatibility:string; readonly contentVersion:number;
    readonly modContext: {format: 1; signature: string; contractSha256: string; active: {id: string; version: string; sha256: string}[]} | null;
  }
  export interface SaveRequest {
    readonly id: number; readonly operation: "save" | "load" | "delete" | "list"; readonly slot: string;
    readonly state: "queued" | "writing" | "reading" | "working" | "preparing" | "restoring" | "completed" | "failed" | "cancelled";
    readonly error: string; readonly recovered: boolean; readonly captureMs: number; readonly workerMs: number;
    readonly restoreMs: number; readonly bytes: number;
    readonly waitingFor: string;
    readonly queuedMs: number; readonly identityMs: number; readonly workerQueueMs: number; readonly elapsedMs: number;
    readonly migrated:boolean; readonly migrationMs:number; readonly migrationReport:string;
    readonly progress?: { [key: string]: JSONValue };
    readonly progressVersion?: number;
  }
  export interface ScriptFault {
    readonly entity: EntityId; readonly slot: string; readonly asset: string;
    readonly callback: string; readonly message: string; readonly truncated: boolean;
  }
  export const scripts: {
    faults(): ScriptFault[];
    /** Pure bounded data rule. Check the result type before using it. */
    rule(expression: string, ...inputs: (number | boolean)[]): number | boolean |
      "syntax" | "type" | "missing-input" | "limit" | "nonfinite" | "division-by-zero";
  };
  export const saves: {
    readonly mode: "off" | "progress" | "world";
    readonly progressVersion: number;
    /** A save operation or scene replacement is in progress; does not allocate a save service. */
    readonly busy: boolean;
    save(slot: string, options?: SaveOptions): number;
    load(slot: string, options?: SaveLoadOptions): number;
    delete(slot: string): number;
    refresh(): number;
    /** Cached metadata; refresh or a completed operation updates it asynchronously. */
    list(): SaveSlot[];
    exists(slot: string): boolean;
    status(request: number): SaveRequest | null;
    cancel(request: number): boolean;
    exclude(entity: Entity, excluded?: boolean): boolean;
    reference(entity: Entity): string | null;
    resolve(key: string): Entity | null;
  };
  export interface ScriptContext<P extends ScriptProperties = ScriptProperties> {
    entity: Entity; properties: P;
    /** Modern save-load construction; saved state is installed after the constructor. */
    readonly restored: boolean;
    /** Prefab construction data, otherwise null; not automatically assigned to this.state. */
    readonly initialState:JSONValue;
  }
  /** Structural tooling interface, not a runtime-exported base class. */
  export interface OriginShiftEvent {readonly delta:Vec3;readonly origin:Vec3;readonly revision:number}
  export interface ScriptBehaviour {
    state?: JSONValue;
    start?(dt: number): void;
    /** Runs INSTEAD of start after modern slot load; state is already restored. */
    restore?(dt: number): void;
    update?(dt: number): void;
    fixedUpdate?(dt: number): void;
    uiUpdate?(dt: number): void;
    /** After fixed steps, before camera/audio/render; alpha is the renderer interpolation fraction. */
    presentationUpdate?(dt: number, alpha: number): void;
    destroy?(dt: number): void;
    onSignal?(event:SignalEvent):void;
    onUI?(event: UIEvent): void;
    onFracture?(event:FractureEvent):void;
    onAttachmentFailure?(event:AttachmentFailureEvent):void;
    /** After a successful chart publication, before fixedUpdate. Subtract delta from owned local-space position caches. */
    onOriginShift?(event:OriginShiftEvent):void;
    onCollisionEnter?(event: ContactEvent): void;
    onCollisionStay?(event: ContactEvent): void;
    onCollisionExit?(event: ContactEvent): void;
    onTriggerEnter?(event: ContactEvent): void;
    onTriggerStay?(event: ContactEvent): void;
    onTriggerExit?(event: ContactEvent): void;
  }
  /** Diagnostics only: never use measured timings as game/simulation input. */
  export const profiler: {
    /** Calls synchronously exactly once; preserves the callback result/exception, even when capture is off. */
    scope<T>(label: string, callback: () => T): T;
    /** Finite value; sum resets per captured outer frame, latest is newest timestamp, max is largest observation. */
    counter(label: string, value: number, mode?: "sum" | "latest" | "max"): void;
  };

  export interface ModReference {readonly kind: string; readonly value: string;}
  export interface ActiveMod {readonly id: string; readonly name: string; readonly version: string; readonly sha256: string; readonly executable: boolean;}
  export interface ModContribution {readonly owner: string; readonly point: string; readonly name: string; readonly reference: ModReference; readonly data: Record<string, unknown>;}
  /** Detached bounded catalog for the frozen session. Content policy is not a JS sandbox. */
  export const mods: {
    readonly active: ActiveMod[];
    contributions(point: string): ModContribution[];
    resolve(owner: string, name: string): ModReference | null;
  };

}
