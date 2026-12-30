# Recover a paused NES checkpoint

If a game appears frozen after **Continue**, press **Start** on the handheld
or **Options** on a DualShock 4. A checkpoint can preserve an in-game
pause even when the game shows no pause label. **Resume** in the T113Boy
menu only dismisses the system overlay.

## Make a separate copy over SSH

Use this optional command only for a known pause. Close the game first.
Use the same uncompressed `.nes` ROM and FCEUmm core that created the
checkpoint. Select a free output slot. In the example, `.st99` is the
automatic checkpoint and `.st8` appears as manual slot 9.

```sh
cd /mnt/FunKey/.picoarch/data/fceumm
t113-nes-resume "/mnt/NES/Example.nes" "Example.st99" "Example.st8"
```

Some ROMs have a separate subdirectory. Run the command in the directory
containing that ROM's state. In Startup choose the game, then **Browse
saves** and the new slot. Keep the original until you have checked your
progress.

The command loads a copy into the installed core without opening the
screen, audio device or controllers. It checks for a stationary picture,
restores the source again and applies a short player-one Start press in
memory. It then reloads the resulting state and checks for movement before
creating a new file. The extra verification frames stay out of the save.

The tool refuses to overwrite existing files. It cannot tell a pause from
every static title screen or verify that an arbitrary state belongs to a
particular ROM. It does not repair corrupted files. Use **Start new game**
to test the ROM independently of a checkpoint.
