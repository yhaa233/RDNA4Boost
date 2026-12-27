import java.io.File;
import java.nio.file.Path;
import net.minecraftforge.srgutils.IMappingFile;

/** Join Mojang's named -> obfuscated symbols with Forge's obfuscated -> SRG symbols. */
class LocalMappings {
    public static void main(String[] args) throws Exception {
        var moj = IMappingFile.load(new File(args[0]));
        var forge = IMappingFile.load(new File(args[1]));
        var map = moj.chain(forge);
        Path out = Path.of(args[2]);
        map.write(out.resolve("named.srg"), IMappingFile.Format.SRG, false);
        map.reverse().write(out.resolve("reverse.tsrg"), IMappingFile.Format.TSRG, false);
    }
}
