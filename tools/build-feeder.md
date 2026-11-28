# Building the patched DLSS5-Feeder add-on

`payload\dlss5-feed.addon64` is [jlrouzies-fr/DLSS5-Feeder](https://github.com/jlrouzies-fr/DLSS5-Feeder) 1.19.0
(MIT) at commit `16cb1946a8331751b0f89a728b797d895ecdfba1` with `src\dlss5-feed.patch` applied.

The patch exports four variables the ACU hook writes every frame (`acu_jitter`, `acu_armed`, `acu_reset`,
`acu_delivered`) and passes the real camera jitter to DLSS instead of zero, so DLAA can accumulate sub-pixel detail.

```
git clone https://github.com/jlrouzies-fr/DLSS5-Feeder
cd DLSS5-Feeder
git checkout 16cb1946a8331751b0f89a728b797d895ecdfba1
git submodule update --init --recursive
git apply ..\ac-unity-dlss\src\dlss5-feed.patch
```

Then build it the way the Feeder's README describes and copy the 64-bit add-on over `payload\dlss5-feed.addon64`.
`src\DLSS5_Feed.fx` replaces the Feeder's shader of the same name: it builds the depth, motion and mask guides from
the textures the hook publishes instead of estimating motion.
