# 白棚 · baipeng

一套面向白棚人像和 Cosplay 棚拍的 Codex / Claude Code 技能。默认采用**自然光影**流程。全尺寸 RAW 保留人物、道具和实拍光影，逐张用内置生图辅助清理背景。也可以接着已有成片只修脸部清晰度。

白墙沿原来的光向提亮，地面保留反光、鞋底和椅脚的投影。发丝附近按原片亮度连续校色，减轻发缝偏蓝、发顶青边和轮廓过硬。每张的杂物位置由执行者核对并标记。宿主未标记修补区域时，引擎仍会调光，黑帘和灯架不会自动消失。

> 用 $baipeng 处理这组白棚 RAW。每张单独用内置生图去掉黑帘、门和天花板，保留人物和椅子，背景自然偏亮。全部处理，轻修眼部清晰度，原尺寸交付到 P 图后。

> 背景已经修好了。用 $baipeng 把旧成片与同名 RAW 配对，只增强脸部清晰度。保留整组，给我看原尺寸对比。

## 使用条件

本地处理脚本使用 **macOS 14+、Node.js 20+ 和 Xcode Command Line Tools**，依赖本机对相机 RAW 的支持。无需安装 npm 依赖。主要针对单人照，每帧检测一张脸，可框选重定位。

背景编辑需要会话宿主提供内置生图工具。脚本本身不请求生图服务，支持接收对应原片已生成的结果。两端都能运行本地流程，缺少内置生图工具时可在有该能力的宿主逐张生成，再回到同一任务继续。送入生图工具的照片按该宿主的数据处理方式执行。

## 安装

选择需要的安装位置。以下示例让两个客户端共用同一个克隆。已有同名技能时先核对，避免覆盖。在单端使用时只创建对应链接。

```sh
mkdir -p "$HOME/skill-source" "$HOME/.codex/skills" "$HOME/.claude/skills"
git clone https://github.com/FIONN191/baipeng.git "$HOME/skill-source/baipeng" &&
  node "$HOME/skill-source/baipeng/scripts/baipeng.mjs" doctor
```

```sh
for host in .codex .claude; do
  dest="$HOME/$host/skills/baipeng"
  if [ -f "$HOME/skill-source/baipeng/SKILL.md" ] && [ ! -e "$dest" ] && [ ! -L "$dest" ]; then
    ln -s "$HOME/skill-source/baipeng" "$dest"
  fi
done
```

在新会话里，Codex 可用 `$baipeng`，Claude Code 可用 `/baipeng`。也可以直接说明白棚修图需求和原片、输出目录。如果本机已有技能同步工具，按已有共享目录规则安装。

## 处理和交付

| 阶段 | 内容 |
| --- | --- |
| 显影 | 按明确清单登记 RAW，保留原件和历史版本 |
| 背景 | 每张单独生图，参考棚光，在标记的局部清理杂物。独立导出人物保护和实际修补蒙版 |
| 重修 | 用 `revise` 新建版本，核对当张显影与生图来源，保留旧版对照，不沿用旧版目检状态 |
| 脸部 | 从同帧 RAW 提取眼部细节，按左右眼分别处理。生成式补偿需要明确授权，并单独存放 |
| 核验 | 支持续跑、局部修补及逐张目检。成片按原像素输出 sRGB JPEG，附离线对比页和只含主版的 ZIP |

离线对比页可并排或拖动分界线看全图，也可直接打开原尺寸主版、定位发顶和核对眼部裁片。重度失焦的真实细节无法保证恢复。主版不使用生成脸，JPEG 仍会重新编码。细链、透明椅、白色衣物等复杂边缘需要复核。仓库不含照片、客户资料或模型权重。

查看 [技能入口](SKILL.md)、[执行手册与命令](references/workflow.md) 和 [逐张提示词及质检规范](references/retouch.md)。本地回归检查使用 `node --test tests/*.test.mjs`，不需要上传照片。
