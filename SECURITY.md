# Security

This firmware sends commands to a heating appliance that burns fuel. A bug that lets a command through when it
should not is a safety problem, not only a software one.

## Report a problem privately

Use GitHub's private report: the **Security** tab of this repository, then **Report a vulnerability**. Do not open a
public issue for:

- a way to send a command to the stove that the checks in [Safety](docs/safety.md) should refuse;
- a way for someone on the network, or near the board, to control the stove or install firmware without the API
  key;
- a secret or private value that the firmware logs, shows as an entity, or leaves in a build.

Say what you did, what the board did, and the firmware code of your stove (`D002`, the "Stove firmware code"
entity). Logs help; remove your Wi-Fi name and IP addresses first.

## What is covered

Only the latest release tag and the latest commit of `main`. There are no release branches.

## Not covered here

- The stove itself and its controller. Report those to the stove's maker.
- ESPHome and its components. Report those to the [ESPHome project](https://github.com/esphome/esphome/security).
