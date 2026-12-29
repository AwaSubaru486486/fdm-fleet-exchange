#version 330 core

#define TAU 6.28318530718
#define PI 3.14159265359
#define HPI 1.57079632679
layout(std140) uniform Frame{
  mat4 uVP,uV,uP,uLVP;
  vec4 uCam;   // 相机，秒
  vec4 uL;     // 主光方向，强度
  vec4 uRes;   // 当前目标 宽 高 1/宽 1/高
  vec4 uK;     // 环境 高光 倒影标志 昼 0..1
  vec4 uSh;    // 阴影：texel、半径/单位、深度范围、偏移
  vec4 uLamp;  // 塔灯 rgb，塔顶 y
  vec4 uHand;  // 秒针角，亮度，时针角，塔顶喷头热度
  vec4 uTowr;  // 塔：长出来的比例，高度，底 y，看台升起 0..1
  vec4 uKey;   // 主光颜色，-
};
#define DAY uK.w
