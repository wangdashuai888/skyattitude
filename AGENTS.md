# Publishing SkyAttitude firmware

When pushing a new firmware version to `main`, also publish a Git tag named
`v<version>` that matches `FW_VERSION` in `src/config.h`. Push the branch and
tag together when possible. The tag triggers GitHub Actions to build the
release and deploy the installer and device update feed.

Verify that the release workflow succeeds and the live update feed advertises
the new version before reporting it as published. An explicit request to keep
changes local or skip publishing takes precedence.
