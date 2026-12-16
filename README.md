# 赛博鱼缸 · AI Passport

把 FoloToy AI Passport 变成一个放在分光棱镜下的桌面鱼缸：纯黑背景上游着会发光的小鱼，敲一敲桌子就会落下鱼食。设备没有运动传感器，敲击靠麦克风识别；说话和音乐会被忽略。完全离线。

## 玩法

- 六种宠物鱼：小丑鱼、蓝倒吊、斗鱼、琉金、神仙鱼、头顶小灯的灯笼鱼，外加一群结队游的霓虹灯鱼。
- 敲击时水面荡开冲击波，鱼先受惊散开，再回来抢食；吃到食物冒爱心。
- 不喂会变饿、变灰、游得慢，但不会死；吃够了会长大，吃饱的成鱼会生小鱼。
- 鱼和设置断电后保留。

| 按键 | 单击 | 长按 |
| --- | --- | --- |
| OK | 喂食 | 开关麦克风监听 |
| ▲ | 敲击灵敏度 低/中/高 | 镜像：左右 / 上下 / 关 |
| ▼ | 每条鱼的状态 | 开关水草和珊瑚 |

画面默认左右镜像，透过棱镜看是正的。

## 构建与烧录

需要 ESP-IDF 5.5.3，目标 ESP32-C3（8 MB Flash，无 PSRAM）。

```bash
./tools/validate.sh            # 主机测试 + 固件构建 + 合并镜像校验
```

验证通过的完整镜像在 `build/FoloToy-AI-Passport-full.bin`，从 `0x0` 烧录。想保留已保存的鱼，请改用分段的 `idf.py flash`，详见 [固件布局与存储数据](docs/development/engineering/firmware-layout.zh_CN.md#烧录与已存数据)。

## 文档

- [应用需求与验收](docs/development/app-requirements.zh_CN.md)（[English](docs/development/app-requirements.md)）
- [AI 开发入口](AGENTS.zh_CN.md) 与 [文档索引](docs/README.zh_CN.md)
