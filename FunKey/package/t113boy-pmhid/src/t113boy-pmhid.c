// SPDX-License-Identifier: GPL-2.0
/* T113Boy STM32L053 power management and HID, based on Jacky Yuen's
 * T113BOY-PMHID driver. Keep the /dev/pmhid-67-* ABI and joystick layout.
 */
#include <linux/delay.h>
#include <linux/fs.h>
#include <linux/i2c.h>
#include <linux/input.h>
#include <linux/interrupt.h>
#include <linux/kref.h>
#include <linux/miscdevice.h>
#include <linux/module.h>
#include <linux/reboot.h>
#include <linux/seq_file.h>
#include <linux/slab.h>
#include <linux/workqueue.h>

#define REG_CONTROL 0x00
#define REG_POWER_PROTOCOL 0x03
#define POWER_PROTOCOL_V1 0xb1
#define REG_POWER_ACK 0x0e
#define REG_VOLTAGE 0x10
#define REG_POWER   0x50
#define REG_SOH     0x60
#define REG_SOC     0x70
#define REG_BUTTONS 0xa0
#define CMD_STANDBY 0x11
#define CMD_RESTART 0x12

static const struct {
	const char *name;
	u8 reg;
	bool signed_word;
} fields[] = {
	{ "control", REG_CONTROL }, { "voltage", REG_VOLTAGE },
	{ "current", 0x20, true }, { "capacity_full", 0x30 },
	{ "current_capacity", 0x40 }, { "power", REG_POWER, true },
	{ "soh", REG_SOH }, { "soc", REG_SOC },
	{ "joy_x", 0x80 }, { "joy_y", 0x90 }, { "joy_btn", REG_BUTTONS },
};

struct pmhid_node {
	struct miscdevice misc;
	struct pmhid *pm;
	unsigned int index;
};

struct pmhid {
	struct i2c_client *client;
	struct input_dev *input;
	struct notifier_block notifier;
	struct delayed_work battery;
	bool power_ack;
	bool low;
	struct pmhid_node nodes[ARRAY_SIZE(fields)];
	/* An open file can outlive I2C unbind. */
	struct kref refs;
	struct mutex lock;
	bool offline;
};

static void pmhid_free(struct kref *ref)
{
	kfree(container_of(ref, struct pmhid, refs));
}

static void pmhid_detach(void *data)
{
	struct pmhid *pm = data;

	mutex_lock(&pm->lock);
	pm->offline = true;
	mutex_unlock(&pm->lock);
	kref_put(&pm->refs, pmhid_free);
}

static int pmhid_show(struct seq_file *seq, void *unused)
{
	struct pmhid_node *node = seq->private;
	struct pmhid *pm = node->pm;
	u8 reg = fields[node->index].reg;
	int value;

	mutex_lock(&pm->lock);
	if (pm->offline)
		value = -ENODEV;
	else if (reg == REG_SOH || reg == REG_CONTROL)
		value = i2c_smbus_read_byte_data(pm->client, reg);
	else
		value = i2c_smbus_read_word_data(pm->client, reg);
	mutex_unlock(&pm->lock);
	if (value < 0)
		return value;
	if (reg == REG_SOC && value > 100)
		return -ERANGE;
	if (fields[node->index].signed_word)
		value = (s16)value;
	seq_printf(seq, "%d\n", value);
	return 0;
}

static int pmhid_open(struct inode *inode, struct file *file)
{
	struct pmhid_node *node = container_of(file->private_data,
					      struct pmhid_node, misc);
	int ret;

	/* misc_open supplies the miscdevice here. seq_open expects NULL. */
	file->private_data = NULL;
	ret = single_open(file, pmhid_show, node);
	if (!ret)
		kref_get(&node->pm->refs);
	return ret;
}

static int pmhid_release(struct inode *inode, struct file *file)
{
	struct seq_file *seq = file->private_data;
	struct pmhid_node *node = seq->private;

	kref_put(&node->pm->refs, pmhid_free);
	return single_release(inode, file);
}

static ssize_t pmhid_write(struct file *file, const char __user *buf,
			   size_t count, loff_t *pos)
{
	struct seq_file *seq = file->private_data;
	struct pmhid_node *node = seq->private;
	struct pmhid *pm = node->pm;
	u8 command;
	int ret;

	if (fields[node->index].reg != REG_CONTROL)
		return -EPERM;
	ret = kstrtou8_from_user(buf, count, 0, &command);
	if (ret)
		return ret;
	mutex_lock(&pm->lock);
	ret = pm->offline ? -ENODEV :
		i2c_smbus_write_byte_data(pm->client, REG_CONTROL, command);
	mutex_unlock(&pm->lock);
	if (ret)
		return ret;
	return count;
}

static const struct file_operations pmhid_fops = {
	.owner = THIS_MODULE,
	.open = pmhid_open,
	.release = pmhid_release,
	.read = seq_read,
	.write = pmhid_write,
	.llseek = no_llseek,
};

static const unsigned short keys[16] = {
	KEY_POWER, BTN_MODE, BTN_SELECT, BTN_START,
	BTN_A, BTN_B, BTN_X, BTN_Y,
	/* Bits 8..11 are the D-pad. */
	[12] = BTN_TL, BTN_TL2, BTN_TR, BTN_TR2,
};

static irqreturn_t pmhid_irq(int irq, void *data)
{
	struct pmhid *pm = data;
	int i, buttons = i2c_smbus_read_word_data(pm->client, REG_BUTTONS);

	if (buttons < 0)
		return IRQ_HANDLED;
	for (i = 0; i < ARRAY_SIZE(keys); ++i)
		if (keys[i])
			input_report_key(pm->input, keys[i], !!(buttons & BIT(i)));
	input_report_abs(pm->input, ABS_HAT0X,
			 !!(buttons & BIT(11)) - !!(buttons & BIT(10)));
	input_report_abs(pm->input, ABS_HAT0Y,
			 !!(buttons & BIT(9)) - !!(buttons & BIT(8)));
	input_sync(pm->input);
	return IRQ_HANDLED;
}

static void pmhid_battery(struct work_struct *work)
{
	struct pmhid *pm = container_of(to_delayed_work(work), struct pmhid, battery);
	int soc = i2c_smbus_read_word_data(pm->client, REG_SOC);
	int power = i2c_smbus_read_word_data(pm->client, REG_POWER);
	bool low = soc >= 0 && soc < 6 && power >= 0 && (s16)power < 0;

	/* The L053 has a separate 3% cutoff. Allow an orderly shutdown
	 * after two valid low samples, never on a bus error or while charging.
	 */
	if (low && pm->low) {
		dev_warn(&pm->client->dev, "Discharging at %d%%, shutting down\n", soc);
		orderly_poweroff(false);
		return;
	}
	pm->low = low;
	schedule_delayed_work(&pm->battery, 5 * HZ);
}

/* The STM32 queues a command on I2C STOP. A successful write alone
 * does not confirm that the firmware accepted it. Retries are idempotent.
 * Older firmware does not implement readback, so retry bus errors only.
 */
static int pmhid_request_power(struct pmhid *pm, u8 command)
{
	int attempt, ret;

	for (attempt = 0; attempt < 3; attempt++) {
		if (attempt)
			usleep_range(10000, 15000);
		ret = i2c_smbus_write_byte_data(pm->client, REG_CONTROL, command);
		if (ret)
			continue;
		if (!pm->power_ack)
			return 0;
		usleep_range(2000, 3000);
		ret = i2c_smbus_read_byte_data(pm->client, REG_POWER_ACK);
		if (ret == command)
			return 0;
		/* A simultaneous low-battery shutdown wins over restart. */
		if (command == CMD_RESTART && ret == CMD_STANDBY)
			return -ECANCELED;
		if (ret >= 0)
			ret = -EIO;
	}
	return ret;
}

static int pmhid_reboot(struct notifier_block *nb, unsigned long action, void *arg)
{
	struct pmhid *pm = container_of(nb, struct pmhid, notifier);
	u8 command;
	int ret;

	switch (action) {
	case SYS_RESTART:
		/* Older L053 firmware ignores this hint. Linux resets the SoC. */
		command = CMD_RESTART;
		break;
	case SYS_HALT:
	case SYS_POWER_OFF:
		command = CMD_STANDBY;
		break;
	default:
		return NOTIFY_DONE;
	}
	cancel_delayed_work_sync(&pm->battery);
	disable_irq(pm->client->irq);
	ret = pmhid_request_power(pm, command);
	enable_irq(pm->client->irq);
	if (ret)
		dev_err(&pm->client->dev, "Power command %#x failed (%d)\n", command, ret);
	else if (pm->power_ack)
		dev_info(&pm->client->dev, "STM32 accepted power command %#x\n", command);
	else
		dev_info(&pm->client->dev, "Sent power command %#x\n", command);
	return NOTIFY_DONE;
}

static void pmhid_unregister_node(void *data)
{
	misc_deregister(data);
}

static int pmhid_probe(struct i2c_client *client, const struct i2c_device_id *id)
{
	struct device *dev = &client->dev;
	struct pmhid *pm;
	int i, ret;

	if (!i2c_check_functionality(client->adapter, I2C_FUNC_SMBUS_WORD_DATA |
				     I2C_FUNC_SMBUS_BYTE_DATA))
		return -EOPNOTSUPP;
	ret = i2c_smbus_read_word_data(client, REG_SOC);
	if (ret < 0)
		return ret;

	pm = kzalloc(sizeof(*pm), GFP_KERNEL);
	if (!pm)
		return -ENOMEM;
	pm->client = client;
	pm->power_ack = i2c_smbus_read_byte_data(client, REG_POWER_PROTOCOL) ==
			POWER_PROTOCOL_V1;
	kref_init(&pm->refs);
	mutex_init(&pm->lock);
	ret = devm_add_action_or_reset(dev, pmhid_detach, pm);
	if (ret)
		return ret;
	i2c_set_clientdata(client, pm);
	pm->input = devm_input_allocate_device(dev);
	if (!pm->input)
		return -ENOMEM;
	pm->input->name = "T113BOY PMHID Joystick";
	pm->input->phys = "i2c-pmhid/input0";
	pm->input->id.bustype = BUS_I2C;
	pm->input->id.vendor = 1;
	pm->input->id.product = 1;
	pm->input->id.version = 0x100;
	for (i = 0; i < ARRAY_SIZE(keys); ++i)
		if (keys[i])
			input_set_capability(pm->input, EV_KEY, keys[i]);
	input_set_abs_params(pm->input, ABS_HAT0X, -1, 1, 0, 0);
	input_set_abs_params(pm->input, ABS_HAT0Y, -1, 1, 0, 0);
	/* SDL 1.2 requires both axes to recognize a joystick. Keep them
	 * centered on boards with no stick, as in the original driver.
	 */
	input_set_abs_params(pm->input, ABS_X, 0, 1024, 0, 0);
	input_set_abs_params(pm->input, ABS_Y, 0, 1024, 0, 0);
	input_abs_set_val(pm->input, ABS_X, 512);
	input_abs_set_val(pm->input, ABS_Y, 512);
	ret = input_register_device(pm->input);
	if (ret)
		return ret;

	/* Only enable the threaded IRQ once input reporting is ready. */
	ret = devm_request_threaded_irq(dev, client->irq, NULL, pmhid_irq,
					IRQF_ONESHOT, "pmhid_irq", pm);
	if (ret)
		return ret;
	for (i = 0; i < ARRAY_SIZE(fields); ++i) {
		struct pmhid_node *node = &pm->nodes[i];

		node->pm = pm;
		node->index = i;
		node->misc.minor = MISC_DYNAMIC_MINOR;
		node->misc.name = devm_kasprintf(dev, GFP_KERNEL, "pmhid-%02x-%s",
						 client->addr, fields[i].name);
		if (!node->misc.name)
			return -ENOMEM;
		node->misc.parent = dev;
		node->misc.fops = &pmhid_fops;
		node->misc.mode = fields[i].reg == REG_CONTROL ? 0600 : 0444;
		ret = misc_register(&node->misc);
		if (ret)
			return ret;
		ret = devm_add_action_or_reset(dev, pmhid_unregister_node, &node->misc);
		if (ret)
			return ret;
	}
	INIT_DELAYED_WORK(&pm->battery, pmhid_battery);
	pm->notifier.notifier_call = pmhid_reboot;
	pm->notifier.priority = -10;
	ret = register_reboot_notifier(&pm->notifier);
	if (ret)
		return ret;
	schedule_delayed_work(&pm->battery, 5 * HZ);
	dev_info(dev, "STM32 PMHID input and power control ready\n");
	return 0;
}

static int pmhid_remove(struct i2c_client *client)
{
	struct pmhid *pm = i2c_get_clientdata(client);

	unregister_reboot_notifier(&pm->notifier);
	cancel_delayed_work_sync(&pm->battery);
	return 0;
}

static const struct of_device_id pmhid_of_match[] = {
	{ .compatible = "t113boy,pmhid" },
	{}
};
MODULE_DEVICE_TABLE(of, pmhid_of_match);

static struct i2c_driver pmhid_driver = {
	.driver = {
		.name = "t113boy-pmhid",
		.of_match_table = pmhid_of_match,
	},
	.probe = pmhid_probe,
	.remove = pmhid_remove,
};
module_i2c_driver(pmhid_driver);

MODULE_AUTHOR("Jacky Yuen");
MODULE_DESCRIPTION("T113Boy STM32 PMHID joystick, battery and power control");
MODULE_LICENSE("GPL");
