import ghidra.GhidraApplicationLayout;
import ghidra.GhidraLaunchable;
import java.io.File;
import java.util.concurrent.CountDownLatch;
import reva.headless.RevaHeadlessLauncher;

public class RevaHeadlessMain implements GhidraLaunchable {
	@Override
	public void launch(GhidraApplicationLayout layout, String[] args) throws Exception {
		if (args.length < 3) {
			System.err.println("usage: RevaHeadlessMain CONFIG PROJECT_DIR PROJECT_NAME [DISABLED_GROUPS]");
			System.exit(2);
		}
		File config = new File(args[0]);
		File projectDir = new File(args[1]);
		String projectName = args[2];
		RevaHeadlessLauncher launcher = new RevaHeadlessLauncher(config, true, false, projectDir, projectName);
		if (args.length >= 4 && !args[3].isBlank()) {
			launcher.setDisabledToolGroups(args[3]);
		}
		CountDownLatch done = new CountDownLatch(1);
		Runtime.getRuntime().addShutdownHook(new Thread(() -> {
			try {
				launcher.stop();
			} catch (Exception ignored) {
			}
			done.countDown();
		}));
		launcher.start();
		if (!launcher.waitForServer(60000)) {
			System.err.println("ReVa MCP server failed to start within 60s");
			System.exit(1);
		}
		System.out.println("REVA_READY url=http://127.0.0.1:" + launcher.getPort() + "/mcp/message");
		System.out.flush();
		done.await();
	}
}
