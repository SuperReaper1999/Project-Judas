#include "AndroidPlatform.h"
#include <jni.h>
#include <SDL2/SDL_system.h>
#include <atomic>
namespace {std::atomic<bool> audioFocused{true};}
bool AndroidAudioFocused(){return audioFocused.load(std::memory_order_acquire);}
std::string AndroidAccess(const std::string& operation,const std::string& name){
    auto* env=static_cast<JNIEnv*>(SDL_AndroidGetJNIEnv());
    std::string result;
    if(!env)return result;
    if(env->PushLocalFrame(8)<0){env->ExceptionClear();return result;}
    auto activity=static_cast<jobject>(SDL_AndroidGetActivity());
    auto type=activity?env->GetObjectClass(activity):nullptr;
    auto method=type?env->GetMethodID(type,"judasAccess","(Ljava/lang/String;Ljava/lang/String;)Ljava/lang/String;"):nullptr;
    auto op=method?env->NewStringUTF(operation.c_str()):nullptr;
    auto key=op?env->NewStringUTF(name.c_str()):nullptr;
    auto json=key?static_cast<jstring>(env->CallObjectMethod(activity,method,op,key)):nullptr;
    if(!env->ExceptionCheck()&&json){
        if(const auto* bytes=env->GetStringUTFChars(json,nullptr)){
            result=bytes;
            env->ReleaseStringUTFChars(json,bytes);
        }
    }
    if(env->ExceptionCheck())env->ExceptionClear();
    env->PopLocalFrame(nullptr);
    return result;
}
extern "C" JNIEXPORT void JNICALL
Java_org_projectjudas_runtime_JudasActivity_nativeAudioFocus(JNIEnv*,jclass,jboolean focused){
    audioFocused.store(focused==JNI_TRUE,std::memory_order_release);
}

bool AndroidVibration(int amplitude,int milliseconds){
    auto* env=static_cast<JNIEnv*>(SDL_AndroidGetJNIEnv());
    if(!env)return false;
    auto activity=static_cast<jobject>(SDL_AndroidGetActivity());
    if(!activity)return false;
    auto type=env->GetObjectClass(activity);
    auto method=type?env->GetMethodID(type,"judasVibration","(II)Z"):nullptr;
    bool result=method&&env->CallBooleanMethod(activity,method,amplitude,milliseconds)==JNI_TRUE;
    if(env->ExceptionCheck()){env->ExceptionClear();result=false;}
    if(type)env->DeleteLocalRef(type);
    env->DeleteLocalRef(activity);
    return result;
}
